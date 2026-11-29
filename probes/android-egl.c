#define _GNU_SOURCE
/* Native Android EGL and AHardwareBuffer probe for a debuggable app UID. */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/surface_control.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef ANDROMARCHY_SURFACE_PROBE
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <signal.h>
#include <spawn.h>
#include <time.h>
#include <sys/time.h>
#include "gpu_desktop.h"
#endif

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "AndromarchyGpuProbe", __VA_ARGS__)
#define BUFFER_SIZE 64
#define PRODUCER_SOCKET 3

#ifdef ANDROMARCHY_VIRGL_PROBE
#include <stdbool.h>
#include <virglrenderer.h>
#include <virgl_protocol.h>
#include <virgl_hw.h>
#endif

#ifndef ANDROMARCHY_SURFACE_PROBE
static PFNEGLCREATESYNCKHRPROC create_sync;
static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
static PFNEGLWAITSYNCKHRPROC wait_sync;
static PFNEGLDUPNATIVEFENCEFDANDROIDPROC duplicate_fence;
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC native_client_buffer;
static PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC image_storage;

#endif

/* The buffer handle and its sync file travel in separate SOCK_SEQPACKET messages. */
static int send_fence(int socket, char byte, int fence)
{
    if (fence < 0)
        return TEMP_FAILURE_RETRY(send(socket, &byte, sizeof(byte), MSG_NOSIGNAL)) == sizeof(byte)
            ? 0 : -1;

    struct iovec iov = { .iov_base = &byte, .iov_len = sizeof(byte) };
    union {
        struct cmsghdr align;
        char data[CMSG_SPACE(sizeof(int))];
    } control = {0};
    struct msghdr msg = {
        .msg_iov = &iov, .msg_iovlen = 1,
        .msg_control = control.data, .msg_controllen = sizeof(control.data),
    };
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(fence));
    memcpy(CMSG_DATA(cmsg), &fence, sizeof(fence));
    return TEMP_FAILURE_RETRY(sendmsg(socket, &msg, MSG_NOSIGNAL)) == sizeof(byte) ? 0 : -1;
}

static int receive_fence(int socket, char *notice)
{
    char byte;
    struct iovec iov = { .iov_base = &byte, .iov_len = sizeof(byte) };
    union {
        struct cmsghdr align;
        char data[CMSG_SPACE(sizeof(int))];
    } control = {0};
    struct msghdr msg = {
        .msg_iov = &iov, .msg_iovlen = 1,
        .msg_control = control.data, .msg_controllen = sizeof(control.data),
    };
    if (TEMP_FAILURE_RETRY(recvmsg(socket, &msg, MSG_CMSG_CLOEXEC)) != sizeof(byte))
        return -1;
    if (notice)
        *notice = byte;
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    int fence;
    if (!cmsg || cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS ||
            cmsg->cmsg_len != CMSG_LEN(sizeof(fence)))
        return -1;
    memcpy(&fence, CMSG_DATA(cmsg), sizeof(fence));
    return fence;
}

static int open_frame_socket(const char *path)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(address.sun_path))
        return -1;
    strcpy(address.sun_path, path);
    int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (listener < 0)
        return -1;

    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0) {
        close(listener);
        return -1;
    }
    if (listen(listener, 1) != 0) {
        close(listener);
        unlink(path);
        return -1;
    }
    LOG("Waiting for a VirGL frame at %s", path);
    return listener;
}

static int poll_frame(int listener, int timeout_ms)
{
    struct pollfd fd = { .fd = listener, .events = POLLIN };
    if (poll(&fd, 1, timeout_ms) > 0)
        return accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    return -1;
}

static int accept_frame(const char *path)
{
    int listener = open_frame_socket(path);
    if (listener < 0)
        return -1;
    int connection = poll_frame(listener, 15000);
    close(listener);
    unlink(path);
    return connection;
}

#ifndef ANDROMARCHY_SURFACE_PROBE
static int wait_for_producer(EGLDisplay display, int socket)
{
    int fence = receive_fence(socket, NULL);
    if (fence < 0)
        return -1;

    const EGLint attrs[] = { EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fence, EGL_NONE };
    EGLSyncKHR sync = create_sync(display, EGL_SYNC_NATIVE_FENCE_ANDROID, attrs);
    if (sync == EGL_NO_SYNC_KHR) {
        close(fence); /* EGL takes ownership only when creation succeeds. */
        return -1;
    }

    EGLBoolean waited = wait_sync(display, sync, 0);
    destroy_sync(display, sync);
    return waited == EGL_TRUE ? 0 : -1;
}

static int export_fence(EGLDisplay display)
{
    EGLSyncKHR sync = create_sync(display, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
    if (sync == EGL_NO_SYNC_KHR)
        return -1;

    glFlush();
    int fence = duplicate_fence(display, sync);
    destroy_sync(display, sync);
    return fence;
}

static int send_buffer(EGLDisplay display, int socket, AHardwareBuffer *buffer)
{
    int fence = export_fence(display);
    if (fence < 0)
        return -1;

    int result = AHardwareBuffer_sendHandleToUnixSocket(buffer, socket);
    if (result == 0)
        result = send_fence(socket, 0, fence);
    close(fence);
    return result;
}

#endif

#ifdef ANDROMARCHY_SURFACE_PROBE
static void on_presented(void *context, ASurfaceTransactionStats *stats)
{
    (void)context;
    long long latch = ASurfaceTransactionStats_getLatchTime(stats);
    int fence = ASurfaceTransactionStats_getPresentFenceFd(stats);
    if (fence < 0) {
        LOG("Surface transaction latched at %lld ns; no present fence", latch);
        return;
    }

    struct pollfd fd = { .fd = fence, .events = POLLIN };
    int result = poll(&fd, 1, 1000);
    LOG("Surface present fence %s, latch %lld ns",
        result > 0 && (fd.revents & POLLIN) ? "signalled" : "did not signal", latch);
    close(fence);
}

enum stream_notice {
    STREAM_COMMITTED = 1,
    STREAM_PRESENTED,
};

typedef void (*set_on_commit_fn)(ASurfaceTransaction *, void *, ASurfaceTransaction_OnCommit);
typedef void (*set_buffer_with_release_fn)(ASurfaceTransaction *, ASurfaceControl *,
                                           AHardwareBuffer *, int, void *,
                                           ASurfaceTransaction_OnBufferRelease);

struct stream_callbacks {
    int complete_socket;
    int commit_socket;
    set_on_commit_fn set_on_commit;
    set_buffer_with_release_fn set_with_release;
};

static void on_stream_committed(void *context, ASurfaceTransactionStats *stats)
{
    (void)stats;
    int socket = (int)(intptr_t)context;
    send_fence(socket, STREAM_COMMITTED, -1);
    close(socket);
}

static void on_stream_presented(void *context, ASurfaceTransactionStats *stats)
{
    int socket = (int)(intptr_t)context;
    int fence = ASurfaceTransactionStats_getPresentFenceFd(stats);
    send_fence(socket, STREAM_PRESENTED, fence);
    if (fence >= 0)
        close(fence);
    close(socket);
}

static void on_buffer_released(void *context, int fence)
{
    int connection = (int)(intptr_t)context;
    send_fence(connection, 1, fence);
    if (fence >= 0)
        close(fence);
    close(connection);
}

static int present_buffer(ANativeWindow *window, ASurfaceControl *layer,
                          AHardwareBuffer *buffer, int fence,
                          const struct stream_callbacks *callbacks, int connection)
{
    AHardwareBuffer_Desc desc;
    AHardwareBuffer_describe(buffer, &desc);
    const ARect source = { .right = desc.width, .bottom = desc.height };
    const ARect destination = {
        .right = ANativeWindow_getWidth(window),
        .bottom = ANativeWindow_getHeight(window),
    };
    if (destination.right <= 0 || destination.bottom <= 0)
        return -1;

    ASurfaceTransaction *transaction = ASurfaceTransaction_create();
    if (!transaction)
        return -1;

    /* SurfaceFlinger waits on the acquire fence and owns the FD. */
    set_buffer_with_release_fn set_with_release = callbacks ? callbacks->set_with_release : NULL;
    int release_socket = set_with_release ? fcntl(connection, F_DUPFD_CLOEXEC, 0) : -1;
    if (release_socket >= 0)
        set_with_release(transaction, layer, buffer, fence, (void *)(intptr_t)release_socket,
                         on_buffer_released);
    else
        ASurfaceTransaction_setBuffer(transaction, layer, buffer, fence);
    ASurfaceTransaction_setGeometry(transaction, layer, &source, &destination, 0);
    ASurfaceTransaction_setVisibility(transaction, layer, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    if (callbacks) {
        if (callbacks->commit_socket >= 0)
            callbacks->set_on_commit(transaction, (void *)(intptr_t)callbacks->commit_socket, on_stream_committed);
        ASurfaceTransaction_setOnComplete(transaction, (void *)(intptr_t)callbacks->complete_socket,
                                          on_stream_presented);
    } else {
        ASurfaceTransaction_setOnComplete(transaction, NULL, on_presented);
    }
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
    return 0;
}

#else
/* Model the VirGL handoff: the renderer owns a texture, and Android owns the
 * presentation buffer. Copy between them on the GPU before exporting a fence. */
static int render_and_blit(GLuint output, int pattern, GLuint source)
{
    GLuint fb, texture = source;
    glGenFramebuffers(1, &fb);
    if (!source) {
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, BUFFER_SIZE, BUFFER_SIZE);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);

    int result = -1;
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        if (!source) {
            glClearColor(1, 0, 1, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            if (pattern) {
                glEnable(GL_SCISSOR_TEST);
                glScissor(0, 0, BUFFER_SIZE / 2, BUFFER_SIZE);
                glClearColor(0, 1, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                glDisable(GL_SCISSOR_TEST);
            }
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, output);
        glBlitFramebuffer(0, 0, BUFFER_SIZE, BUFFER_SIZE,
                          0, 0, BUFFER_SIZE, BUFFER_SIZE, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (glGetError() == GL_NO_ERROR)
            result = 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, output);
    glDeleteFramebuffers(1, &fb);
    if (!source)
        glDeleteTextures(1, &texture);
    return result;
}

static int probe_android_egl(int socket, int receiver, int pattern, GLuint source)
{
    EGLDisplay display = eglGetCurrentDisplay();

    LOG("EGL vendor: %s", eglQueryString(display, EGL_VENDOR));
    LOG("GL renderer: %s", glGetString(GL_RENDERER));

    const AHardwareBuffer_Desc desc = {
        .width = BUFFER_SIZE, .height = BUFFER_SIZE, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
    };
    AHardwareBuffer *buffer = NULL;
    int status = receiver ? AHardwareBuffer_recvHandleFromUnixSocket(socket, &buffer)
                          : AHardwareBuffer_allocate(&desc, &buffer);
    if (status != 0) {
        fprintf(stderr, "AHardwareBuffer %s: %d\n", receiver ? "receive" : "allocate", status);
        return 1;
    }

    EGLImageKHR image = create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                          native_client_buffer(buffer), NULL);
    if (image == EGL_NO_IMAGE_KHR) {
        fprintf(stderr, "AHardwareBuffer EGL image: 0x%x\n", eglGetError());
        AHardwareBuffer_release(buffer);
        return 1;
    }

    GLuint fb, rb;
    glGenFramebuffers(1, &fb);
    glGenRenderbuffers(1, &rb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    image_storage(GL_RENDERBUFFER, image);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);

    int result = 1;
    GLenum complete = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (complete != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "AHardwareBuffer framebuffer: 0x%x\n", complete);
    } else if (!receiver) {
        if (render_and_blit(fb, pattern, source) == 0)
            result = send_buffer(display, socket, buffer);
        if (result != 0)
            LOG("Could not submit rendered buffer and fence: EGL 0x%x", eglGetError());
    } else if (wait_for_producer(display, socket) == 0) {
        uint8_t rgba[4] = {0};
        glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        printf("Received GPU buffer RGBA: %u %u %u %u\n", rgba[0], rgba[1], rgba[2], rgba[3]);
        if (glGetError() == GL_NO_ERROR &&
                rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 255 && rgba[3] == 255)
            result = 0;
    } else {
        fprintf(stderr, "Could not wait for the producer fence\n");
    }

    glDeleteFramebuffers(1, &fb);
    glDeleteRenderbuffers(1, &rb);
    destroy_image(display, image);
    AHardwareBuffer_release(buffer);
    return result;
}

#ifdef ANDROMARCHY_VIRGL_PROBE
struct virgl_egl {
    EGLDisplay display;
    EGLConfig config;
    EGLSurface surface;
};

static virgl_renderer_gl_context virgl_create_context(void *cookie, int scanout,
        struct virgl_renderer_gl_ctx_param *params)
{
    (void)scanout;
    struct virgl_egl *egl = cookie;
    const EGLint attrs[] = {
        EGL_CONTEXT_MAJOR_VERSION, params->major_ver,
        EGL_CONTEXT_MINOR_VERSION, params->minor_ver, EGL_NONE,
    };
    return eglCreateContext(egl->display, egl->config,
                            params->shared ? eglGetCurrentContext() : EGL_NO_CONTEXT, attrs);
}

static void virgl_destroy_context(void *cookie, virgl_renderer_gl_context context)
{
    struct virgl_egl *egl = cookie;
    eglDestroyContext(egl->display, context);
}

static int virgl_make_current(void *cookie, int scanout, virgl_renderer_gl_context context)
{
    (void)scanout;
    struct virgl_egl *egl = cookie;
    EGLSurface surface = context ? egl->surface : EGL_NO_SURFACE;
    return eglMakeCurrent(egl->display, surface, surface, context) ? 0 : -1;
}

static void virgl_write_fence(void *cookie, uint32_t fence)
{
    (void)cookie;
    (void)fence;
}

static int probe_virgl(int socket, struct virgl_egl *egl)
{
    struct virgl_renderer_callbacks callbacks = {
        .version = 1,
        .write_fence = virgl_write_fence,
        .create_gl_context = virgl_create_context,
        .destroy_gl_context = virgl_destroy_context,
        .make_current = virgl_make_current,
    };
    int error = virgl_renderer_init(egl, VIRGL_RENDERER_USE_GLES, &callbacks);
    if (error != 0) {
        LOG("VirGL initialization failed: %d", error);
        return 1;
    }

    enum { context = 1, resource = 1, view = 2, color0 = 1 << 2 };
    struct virgl_renderer_resource_create_args args = {
        .handle = resource, .target = 2, /* PIPE_TEXTURE_2D in the VirGL wire protocol */
        .format = VIRGL_FORMAT_R8G8B8A8_UNORM, .bind = VIRGL_BIND_RENDER_TARGET,
        .width = BUFFER_SIZE, .height = BUFFER_SIZE, .depth = 1, .array_size = 1,
    };
    const char name[] = "Andromarchy presentation probe";
    const uint32_t one = 0x3f800000; /* Float 1.0 in VirGL's clear command. */
    uint32_t commands[] = {
        VIRGL_CMD0(VIRGL_CCMD_CREATE_OBJECT, VIRGL_OBJECT_SURFACE, VIRGL_OBJ_SURFACE_SIZE),
        view, resource, VIRGL_FORMAT_R8G8B8A8_UNORM, 0, 0,
        VIRGL_CMD0(VIRGL_CCMD_SET_FRAMEBUFFER_STATE, 0, VIRGL_SET_FRAMEBUFFER_STATE_SIZE(1)),
        1, 0, view,
        VIRGL_CMD0(VIRGL_CCMD_CLEAR, 0, VIRGL_OBJ_CLEAR_SIZE),
        color0, one, 0, one, one, 0, 0, 0,
    };

    int result = 1;
    error = virgl_renderer_context_create(context, sizeof(name) - 1, name);
    if (error == 0)
        error = virgl_renderer_resource_create(&args, NULL, 0);
    if (error == 0) {
        virgl_renderer_ctx_attach_resource(context, resource);
        error = virgl_renderer_submit_cmd(commands, context, sizeof(commands) / sizeof(commands[0]));
    }
    struct virgl_renderer_resource_info info = {0};
    if (error == 0)
        error = virgl_renderer_resource_get_info(resource, &info);
    if (error == 0 && info.tex_id != 0 && info.width == BUFFER_SIZE && info.height == BUFFER_SIZE) {
        LOG("VirGL command rendered to texture %u (%ux%u)", info.tex_id, info.width, info.height);
        /* submit_cmd leaves its rendering context current, so this blit follows
         * the VirGL clear in the same GPU command stream. */
        result = probe_android_egl(socket, 0, 0, info.tex_id);
    } else {
        LOG("VirGL resource submission failed: %d, texture %u", error, info.tex_id);
    }
    virgl_renderer_cleanup(egl);
    return result;
}
#endif

static int run_probe(int socket, int receiver, int pattern)
{
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) {
        fprintf(stderr, "eglInitialize: 0x%x\n", eglGetError());
        return 1;
    }
    EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE};
    EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLint surface_attrs[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
    EGLConfig cfg;
    EGLint count;
    if (!eglChooseConfig(d, attrs, &cfg, 1, &count) || count == 0) {
        eglTerminate(d);
        return 2;
    }
    EGLContext ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ctx_attrs);
    EGLSurface surface = eglCreatePbufferSurface(d, cfg, surface_attrs);
    if (ctx == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE || !eglMakeCurrent(d, surface, surface, ctx)) {
        fprintf(stderr, "EGL context setup: 0x%x\n", eglGetError());
        if (surface != EGL_NO_SURFACE)
            eglDestroySurface(d, surface);
        if (ctx != EGL_NO_CONTEXT)
            eglDestroyContext(d, ctx);
        eglTerminate(d);
        return 3;
    }
    create_sync = (PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
    destroy_sync = (PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
    wait_sync = (PFNEGLWAITSYNCKHRPROC)eglGetProcAddress("eglWaitSyncKHR");
    duplicate_fence = (PFNEGLDUPNATIVEFENCEFDANDROIDPROC)eglGetProcAddress("eglDupNativeFenceFDANDROID");
    create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    native_client_buffer = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    image_storage = (PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
    int status = 1;
    if (create_sync && destroy_sync && wait_sync && duplicate_fence && create_image &&
            destroy_image && native_client_buffer && image_storage) {
#ifdef ANDROMARCHY_VIRGL_PROBE
        if (!receiver) {
            struct virgl_egl egl = { .display = d, .config = cfg, .surface = surface };
            status = probe_virgl(socket, &egl);
        } else
#endif
        {
            status = probe_android_egl(socket, receiver, pattern, 0);
        }
    } else {
        fprintf(stderr, "Required EGL image or fence entry points are unavailable\n");
    }
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(d, surface);
    eglDestroyContext(d, ctx);
    eglTerminate(d);
    return status;
}

#endif

#ifdef ANDROMARCHY_SURFACE_PROBE
static int receive_on_layer(int socket, ANativeWindow *window, ASurfaceControl *layer,
                            const struct stream_callbacks *callbacks)
{
    /* A VirGL connection is opened just before exporting its buffer. Bound the
     * time it can hold up the other frame's completion or a Surface replacement. */
    const struct timeval timeout = callbacks
        ? (struct timeval){ .tv_usec = 200000 } : (struct timeval){ .tv_sec = 5 };
    if (setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0)
        return -1;

    AHardwareBuffer *buffer = NULL;
    if (AHardwareBuffer_recvHandleFromUnixSocket(socket, &buffer) != 0)
        return -1;

    int fence = receive_fence(socket, NULL);
    int result = -1;
    if (fence >= 0) {
        result = present_buffer(window, layer, buffer, fence, callbacks, socket);
        if (result != 0)
            close(fence);
    }
    AHardwareBuffer_release(buffer);
    return result;
}

static int receive_and_present(int socket, ANativeWindow *window)
{
    ASurfaceControl *layer = ASurfaceControl_createFromWindow(window, "Andromarchy GPU probe");
    if (!layer)
        return -1;
    int result = receive_on_layer(socket, window, layer, NULL);
    ASurfaceControl_release(layer);
    return result;
}

enum {
    MAX_PENDING_FRAMES = 2,
    STREAM_POLL_MS = 200,
    STREAM_PRESENT_TIMEOUT_MS = 500,
};

struct pending_frame {
    int notices;
    int present_fence;
    bool committed;
    int64_t deadline_ms; /* Zero means the slot is free. */
};

static int64_t monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void close_pending_frame(struct pending_frame *frame)
{
    if (frame->notices >= 0)
        close(frame->notices);
    if (frame->present_fence >= 0)
        close(frame->present_fence);
    *frame = (struct pending_frame){ .notices = -1, .present_fence = -1 };
}

static bool submit_stream_frame(int connection, ANativeWindow *window, ASurfaceControl *layer,
                                struct pending_frame *frame, set_on_commit_fn set_on_commit,
                                set_buffer_with_release_fn set_with_release)
{
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0)
        return false;
    struct stream_callbacks callbacks = {
        .complete_socket = sockets[1],
        .commit_socket = set_on_commit ? fcntl(sockets[1], F_DUPFD_CLOEXEC, 0) : -1,
        .set_on_commit = set_on_commit,
        .set_with_release = set_with_release,
    };
    if (receive_on_layer(connection, window, layer, &callbacks) != 0) {
        if (callbacks.commit_socket >= 0)
            close(callbacks.commit_socket);
        close(sockets[1]);
        close(sockets[0]);
        return false;
    }
    /* The transaction callbacks own the other end of the socket. They can run
     * after this Surface is gone without touching storage owned by the worker. */
    *frame = (struct pending_frame){
        .notices = sockets[0],
        .present_fence = -1,
        .deadline_ms = monotonic_ms() + STREAM_PRESENT_TIMEOUT_MS,
    };
    return true;
}

/* Return one only when the display's present fence has signalled. */
static int advance_pending_frame(struct pending_frame *frame, short events)
{
    if (!events)
        return 0;
    if (!(events & POLLIN))
        return -1;
    if (frame->present_fence >= 0)
        return 1;

    char notice = 0;
    int fence = receive_fence(frame->notices, &notice);
    if (notice == STREAM_COMMITTED && fence < 0) {
        frame->committed = true;
        return 0;
    }
    if (notice != STREAM_PRESENTED || fence < 0) {
        if (fence >= 0)
            close(fence);
        return -1;
    }
    frame->committed = true;
    frame->present_fence = fence;
    close(frame->notices);
    frame->notices = -1;
    return 0;
}

JNIEXPORT jint JNICALL Java_andro_marchy_Native_nativeListenForGpuStream(
        JNIEnv *env, jclass clazz, jobject surface, jstring socket_path, jstring flag_path,
        jstring failed_path, jstring ready_path, jobject stop)
{
    (void)clazz;
    jclass stop_class = (*env)->GetObjectClass(env, stop);
    jmethodID is_stopped = (*env)->GetMethodID(env, stop_class, "get", "()Z");
    if (!is_stopped)
        return 1;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window)
        return 1;
    const char *path = (*env)->GetStringUTFChars(env, socket_path, NULL);
    const char *failed = path ? (*env)->GetStringUTFChars(env, failed_path, NULL) : NULL;
    const char *ready = failed ? (*env)->GetStringUTFChars(env, ready_path, NULL) : NULL;
    const char *flag = ready && flag_path ? (*env)->GetStringUTFChars(env, flag_path, NULL) : NULL;
    ASurfaceControl *layer = ready && (!flag_path || flag)
        ? ASurfaceControl_createFromWindow(window, "Andromarchy VirGL stream") : NULL;
    if (layer)
        unlink(path); /* The previous app process may have been killed with the socket still bound. */
    int listener = layer ? open_frame_socket(path) : -1;
    unsigned presented = 0;
    bool stream_failed = false;
    if (listener >= 0) {
        set_on_commit_fn set_on_commit =
            (set_on_commit_fn)dlsym(RTLD_DEFAULT, "ASurfaceTransaction_setOnCommit");
        set_buffer_with_release_fn set_with_release =
            (set_buffer_with_release_fn)dlsym(RTLD_DEFAULT, "ASurfaceTransaction_setBufferWithRelease");
        struct pending_frame frames[MAX_PENDING_FRAMES] = {
            { .notices = -1, .present_fence = -1 },
            { .notices = -1, .present_fence = -1 },
        };
        uint64_t last_present_commit = andromarchy_skipped_software_frames();
        unsigned missed_polls = 0;
        while (!stream_failed && !(*env)->CallBooleanMethod(env, stop, is_stopped) &&
               access(failed, F_OK) != 0 && (!flag || access(flag, F_OK) == 0)) {
            const int64_t now_ms = monotonic_ms();
            int timeout_ms = STREAM_POLL_MS;
            struct pending_frame *free_slot = NULL;
            struct pollfd fds[1 + MAX_PENDING_FRAMES] = {
                { .fd = -1, .events = POLLIN },
            };
            unsigned pending = 0;
            bool waiting_for_commit = false;
            for (unsigned i = 0; i < MAX_PENDING_FRAMES; ++i) {
                struct pending_frame *frame = &frames[i];
                fds[i + 1] = (struct pollfd){ .fd = -1, .events = POLLIN };
                if (!frame->deadline_ms) {
                    free_slot = frame;
                    continue;
                }
                ++pending;
                waiting_for_commit |= !frame->committed;
                fds[i + 1].fd = frame->present_fence >= 0 ? frame->present_fence : frame->notices;
                int64_t remaining_ms = frame->deadline_ms - now_ms;
                if (remaining_ms < timeout_ms)
                    timeout_ms = remaining_ms > 0 ? (int)remaining_ms : 0;
            }
            /* The first frame must present before pausing SHM. Once a frame
             * commits, a later transaction cannot overwrite it in that vsync. */
            if (free_slot && !waiting_for_commit && (presented || !pending))
                fds[0].fd = listener;

            int polled = poll(fds, 1 + MAX_PENDING_FRAMES, timeout_ms);
            if (polled < 0) {
                if (errno == EINTR)
                    continue;
                stream_failed = true;
                break;
            }
            if (polled == 0 && !pending) {
                /* SHM commits continue when the compositor draws. Two newer
                 * commits and two empty polls distinguish a stall from idle
                 * or a single commit reported after its present fence. */
                if (presented && andromarchy_skipped_software_frames() - last_present_commit >= 2 &&
                    ++missed_polls >= 2) {
                    LOG("VirGL stopped presenting while Hyprland was drawing");
                    stream_failed = true;
                }
                continue;
            }
            const int64_t checked_ms = monotonic_ms();
            for (unsigned i = 0; i < MAX_PENDING_FRAMES; ++i) {
                struct pending_frame *frame = &frames[i];
                if (!frame->deadline_ms)
                    continue;
                short events = fds[i + 1].revents;
                int result = advance_pending_frame(frame, events);
                if (result < 0 || (!events && checked_ms >= frame->deadline_ms)) {
                    LOG("VirGL presentation %s", result < 0 ? "failed" : "timed out");
                    stream_failed = true;
                    break;
                }
                if (result == 0)
                    continue;
                close_pending_frame(frame);
                last_present_commit = andromarchy_skipped_software_frames();
                missed_polls = 0;
                ++presented;
                if (presented == 1 && !(*env)->CallBooleanMethod(env, stop, is_stopped)) {
                    int ready_fd = open(ready, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
                    if (ready_fd >= 0)
                        close(ready_fd);
                }
                if (presented == 1 || presented % 30 == 0)
                    LOG("VirGL stream presented %u frames", presented);
            }
            if (stream_failed || !fds[0].revents ||
                    (*env)->CallBooleanMethod(env, stop, is_stopped))
                continue;
            if (!(fds[0].revents & POLLIN)) {
                stream_failed = true;
                continue;
            }
            int connection = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
            if (connection < 0) {
                stream_failed = errno != EINTR;
                continue;
            }
            stream_failed = !submit_stream_frame(connection, window, layer, free_slot,
                                                 set_on_commit, set_with_release);
            close(connection);
        }
        for (unsigned i = 0; i < MAX_PENDING_FRAMES; ++i)
            close_pending_frame(&frames[i]);
        if (stream_failed && !(*env)->CallBooleanMethod(env, stop, is_stopped)) {
            int failed_fd = open(failed, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
            if (failed_fd >= 0)
                close(failed_fd);
        }
        unlink(ready);
        close(listener);
        unlink(path);
    }
    if (layer) {
        ASurfaceTransaction *detach = ASurfaceTransaction_create();
        if (detach) {
            ASurfaceTransaction_reparent(detach, layer, NULL);
            ASurfaceTransaction_apply(detach);
            ASurfaceTransaction_delete(detach);
        }
        ASurfaceControl_release(layer);
    }
    if (flag)
        (*env)->ReleaseStringUTFChars(env, flag_path, flag);
    if (ready)
        (*env)->ReleaseStringUTFChars(env, ready_path, ready);
    if (failed)
        (*env)->ReleaseStringUTFChars(env, failed_path, failed);
    if (path)
        (*env)->ReleaseStringUTFChars(env, socket_path, path);
    ANativeWindow_release(window);
    LOG("VirGL stream ended after %u presented frames", presented);
    return presented ? 0 : 1;
}

JNIEXPORT jint JNICALL Java_andro_marchy_Native_nativeListenForGpuFrame(
        JNIEnv *env, jclass clazz, jobject surface, jstring socket_path)
{
    (void)clazz;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window)
        return 1;

    const char *path = (*env)->GetStringUTFChars(env, socket_path, NULL);
    int connection = path ? accept_frame(path) : -1;
    int result = -1;
    if (connection >= 0) {
        result = receive_and_present(connection, window);
        close(connection);
    }
    if (path)
        (*env)->ReleaseStringUTFChars(env, socket_path, path);
    ANativeWindow_release(window);
    LOG("External VirGL Surface submission: %s", result == 0 ? "passed" : "failed");
    return result;
}

JNIEXPORT jint JNICALL Java_andro_marchy_GpuSurfaceProbeActivity_present(
        JNIEnv *env, jclass clazz, jobject surface, jstring executable)
{
    (void)clazz;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window)
        return 1;

    const char *path = (*env)->GetStringUTFChars(env, executable, NULL);
    int sockets[2];
    int result = -1;
    if (path && socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0) {
        posix_spawn_file_actions_t actions;
        int error = posix_spawn_file_actions_init(&actions);
        pid_t producer;
        if (error == 0) {
            error = posix_spawn_file_actions_adddup2(&actions, sockets[1], PRODUCER_SOCKET);
            if (error == 0) {
                char *const argv[] = { (char *)path, "--surface-producer", NULL };
                extern char **environ;
                error = posix_spawn(&producer, path, &actions, NULL, argv, environ);
            }
            posix_spawn_file_actions_destroy(&actions);
        }
        close(sockets[1]);
        if (error != 0) {
            LOG("Could not start GPU producer: %s", strerror(error));
        } else {
            result = receive_and_present(sockets[0], window);
        }
        close(sockets[0]);
        if (error == 0) {
            if (result != 0)
                kill(producer, SIGKILL);
            int status;
            if (waitpid(producer, &status, 0) != producer || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
                result = -1;
        }
    }
    if (path)
        (*env)->ReleaseStringUTFChars(env, executable, path);
    ANativeWindow_release(window);
    LOG("Cross-process Surface submission: %s", result == 0 ? "passed" : "failed");
    return result;
}
#else
int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--surface-producer") == 0) {
        alarm(10);
        return run_probe(PRODUCER_SOCKET, 0, 1);
    }

    if (argc == 3 && strcmp(argv[1], "--receive-frame") == 0) {
        alarm(20);
        int socket = accept_frame(argv[2]);
        if (socket < 0)
            return 1;
        int result = run_probe(socket, 1, 0);
        close(socket);
        return result;
    }

    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0) {
        perror("socketpair");
        return 1;
    }

    /* Fork before either process initializes the Android graphics driver. */
    pid_t producer = fork();
    if (producer < 0) {
        perror("fork");
        return 1;
    }

    alarm(15);
    if (producer == 0) {
        close(sockets[0]);
        int result = run_probe(sockets[1], 0, 0);
        close(sockets[1]);
        _exit(result);
    }

    close(sockets[1]);
    int result = run_probe(sockets[0], 1, 0);
    close(sockets[0]);
    int status;
    if (waitpid(producer, &status, 0) != producer || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        result = 1;
    printf("Cross-process Android GPU buffer probe: %s\n", result == 0 ? "passed" : "failed");
    return result;
}
#endif
