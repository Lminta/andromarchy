/* Native Android EGL and AHardwareBuffer probe for a debuggable app UID. */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "AndromarchyGpuProbe", __VA_ARGS__)

static int probe_android_egl(void)
{
    EGLDisplay display = eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY)
        return 1;

    LOG("EGL vendor: %s", eglQueryString(display, EGL_VENDOR));
    LOG("EGL extensions: %s", eglQueryString(display, EGL_EXTENSIONS));
    LOG("GL renderer: %s", glGetString(GL_RENDERER));
    LOG("GL version: %s", glGetString(GL_VERSION));

    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC native_client =
        (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    PFNEGLCREATEIMAGEKHRPROC create_image =
        (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNEGLDESTROYIMAGEKHRPROC destroy_image =
        (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC image_storage =
        (PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
    if (!native_client || !create_image || !destroy_image || !image_storage)
        return 2;

    const AHardwareBuffer_Desc desc = {
        .width = 64, .height = 64, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,
    };
    AHardwareBuffer *buffer = NULL;
    int status = AHardwareBuffer_allocate(&desc, &buffer);
    LOG("AHardwareBuffer allocation: %d", status);
    if (status != 0)
        return 3;

    EGLImageKHR image = create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, native_client(buffer), NULL);
    if (image == EGL_NO_IMAGE_KHR) {
        LOG("AHardwareBuffer EGL image error: 0x%x", eglGetError());
        AHardwareBuffer_release(buffer);
        return 4;
    }

    GLint old_draw, old_read, old_renderbuffer;
    GLfloat old_clear[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &old_draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &old_read);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &old_renderbuffer);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, old_clear);
    GLuint fb, rb;
    glGenFramebuffers(1, &fb);
    glGenRenderbuffers(1, &rb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    image_storage(GL_RENDERBUFFER, image);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);

    GLenum complete = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    int result = 5;
    if (complete == GL_FRAMEBUFFER_COMPLETE) {
        glClearColor(1, 0, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        void *pixels = NULL;
        status = AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_RARELY, -1, NULL, &pixels);
        LOG("AHardwareBuffer CPU read lock: %d", status);
        if (status == 0) {
            const uint8_t *rgba = pixels;
            LOG("AHardwareBuffer RGBA: %u %u %u %u", rgba[0], rgba[1], rgba[2], rgba[3]);
            result = rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 255 && rgba[3] == 255 ? 0 : 6;
            AHardwareBuffer_unlock(buffer, NULL);
        }
    } else {
        LOG("AHardwareBuffer framebuffer status: 0x%x, GL error: 0x%x", complete, glGetError());
    }

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, old_draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, old_read);
    glBindRenderbuffer(GL_RENDERBUFFER, old_renderbuffer);
    glClearColor(old_clear[0], old_clear[1], old_clear[2], old_clear[3]);
    glDeleteFramebuffers(1, &fb);
    glDeleteRenderbuffers(1, &rb);
    destroy_image(display, image);
    AHardwareBuffer_release(buffer);
    return result;
}

int main(void)
{
    const char *paths[] = {"/dev/dri/renderD128", "/dev/dri/renderD129", "/dev/dma_heap/system", "/dev/kgsl-3d0"};
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
        int fd = open(paths[i], O_RDWR | O_CLOEXEC);
        printf("%s: %s\n", paths[i], fd >= 0 ? "opened" : strerror(errno));
        if (fd >= 0)
            close(fd);
    }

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
    if (!eglChooseConfig(d, attrs, &cfg, 1, &count) || count == 0)
        return 2;
    EGLContext ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ctx_attrs);
    EGLSurface surface = eglCreatePbufferSurface(d, cfg, surface_attrs);
    if (ctx == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE || !eglMakeCurrent(d, surface, surface, ctx)) {
        fprintf(stderr, "EGL context setup: 0x%x\n", eglGetError());
        return 3;
    }
    int status = probe_android_egl();
    printf("AHardwareBuffer render probe: %d\n", status);
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(d, surface);
    eglDestroyContext(d, ctx);
    eglTerminate(d);
    return status;
}
