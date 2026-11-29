/* Export a marked VirGL framebuffer to the Android presenter. */
#include "andromarchy_android_frame.h"
#include <android/hardware_buffer.h>
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* The vtest server dispatches rendering commands on one thread. Keep at most
 * three buffers in flight and drop a frame when Android has not released any. */
struct frame_slot {
    AHardwareBuffer *buffer;
    EGLDisplay image_display;
    EGLImageKHR image;
    int connection;
    int release_fence;
};

static struct frame_slot pool[] = {
    { .connection = -1, .release_fence = -1 }, { .connection = -1, .release_fence = -1 }, { .connection = -1, .release_fence = -1 },
};

static void destroy_slot_image(struct frame_slot *slot)
{
    if (slot->image != EGL_NO_IMAGE_KHR) {
        eglDestroyImageKHR(slot->image_display, slot->image);
        slot->image = EGL_NO_IMAGE_KHR;
        slot->image_display = EGL_NO_DISPLAY;
    }
}

static void retire_slot_buffer(struct frame_slot *slot)
{
    destroy_slot_image(slot);
    if (slot->buffer) {
        AHardwareBuffer_release(slot->buffer);
        slot->buffer = NULL;
    }
}

void andromarchy_reset_virgl_frames(void)
{
    for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i) {
        struct frame_slot *slot = &pool[i];
        if (slot->connection >= 0)
            close(slot->connection);
        if (slot->release_fence >= 0)
            close(slot->release_fence);
        slot->connection = -1;
        slot->release_fence = -1;
        retire_slot_buffer(slot);
    }
}

static int send_fence(int socket, int fence)
{
    char byte = 0;
    struct iovec iov = { .iov_base = &byte, .iov_len = sizeof(byte) };
    union {
        struct cmsghdr align;
        char data[CMSG_SPACE(sizeof(int))];
    } control = {0};
    struct msghdr message = {
        .msg_iov = &iov, .msg_iovlen = 1,
        .msg_control = control.data, .msg_controllen = sizeof(control.data),
    };
    struct cmsghdr *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(fence));
    memcpy(CMSG_DATA(header), &fence, sizeof(fence));
    return sendmsg(socket, &message, MSG_NOSIGNAL) == sizeof(byte) ? 0 : -1;
}

static int blit_to_buffer(GLuint source, GLsizei width, GLsizei height, struct frame_slot *slot)
{
    EGLDisplay display = eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY)
        return -1;

    // The native-buffer image belongs to the display and can be reused across
    // VirGL contexts. Keep the GL objects local to the current context.
    if (slot->image_display != display) {
        destroy_slot_image(slot);
        if (!epoxy_has_egl_extension(display, "EGL_ANDROID_get_native_client_buffer") ||
            !epoxy_has_egl_extension(display, "EGL_ANDROID_image_native_buffer") ||
            !epoxy_has_egl_extension(display, "EGL_ANDROID_native_fence_sync"))
            return -1;
        slot->image = eglCreateImageKHR(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                       eglGetNativeClientBufferANDROID(slot->buffer), NULL);
        if (slot->image == EGL_NO_IMAGE_KHR)
            return -1;
        slot->image_display = display;
    }

    GLint old_draw, old_read, old_renderbuffer;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &old_draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &old_read);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &old_renderbuffer);
    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLuint draw, renderbuffer;
    glGenFramebuffers(1, &draw);
    glGenRenderbuffers(1, &renderbuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
    glEGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER, slot->image);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source);

    int fence = -1;
    if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
        glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (glGetError() == GL_NO_ERROR) {
            EGLSyncKHR sync = eglCreateSyncKHR(display, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
            if (sync != EGL_NO_SYNC_KHR) {
                glFlush();
                fence = eglDupNativeFenceFDANDROID(display, sync);
                eglDestroySyncKHR(display, sync);
            }
        }
    }

    if (scissor)
        glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, old_draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, old_read);
    glBindRenderbuffer(GL_RENDERBUFFER, old_renderbuffer);
    glDeleteFramebuffers(1, &draw);
    glDeleteRenderbuffers(1, &renderbuffer);
    return fence;
}

static bool slot_available(struct frame_slot *slot)
{
    if (slot->connection >= 0) {
        char released = 0;
        struct iovec iov = { .iov_base = &released, .iov_len = sizeof(released) };
        union {
            struct cmsghdr align;
            char data[CMSG_SPACE(sizeof(int))];
        } control = {0};
        struct msghdr message = {
            .msg_iov = &iov, .msg_iovlen = 1,
            .msg_control = control.data, .msg_controllen = sizeof(control.data),
        };
        ssize_t size = recvmsg(slot->connection, &message, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            return false;
        close(slot->connection);
        slot->connection = -1;

        bool valid = size == sizeof(released) && released == 1 && !(message.msg_flags & MSG_CTRUNC);
        struct cmsghdr *header = (size > 0) ? CMSG_FIRSTHDR(&message) : NULL;
        if (header && header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS &&
                header->cmsg_len == CMSG_LEN(sizeof(int)))
            memcpy(&slot->release_fence, CMSG_DATA(header), sizeof(int));
        else if (header)
            valid = false;

        if (!valid) {
            // A disconnected receiver has not granted permission to overwrite.
            if (slot->release_fence >= 0) {
                close(slot->release_fence);
                slot->release_fence = -1;
            }
            retire_slot_buffer(slot);
        }
    }
    if (slot->release_fence >= 0) {
        struct pollfd fd = { .fd = slot->release_fence, .events = POLLIN };
        int result = poll(&fd, 1, 0);
        if (result == 0 || (result < 0 && errno == EINTR))
            return false;
        close(slot->release_fence);
        slot->release_fence = -1;
        if (result < 0 || !(fd.revents & POLLIN))
            retire_slot_buffer(slot);
    }
    return true;
}

static struct frame_slot *find_slot(uint32_t width, uint32_t height)
{
    struct frame_slot *available = NULL;
    for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i) {
        struct frame_slot *slot = &pool[i];
        if (!slot_available(slot))
            continue;
        if (!available)
            available = slot;
        if (slot->buffer) {
            AHardwareBuffer_Desc desc;
            AHardwareBuffer_describe(slot->buffer, &desc);
            if (desc.width == width && desc.height == height)
                return slot;
        }
    }
    if (available && available->buffer)
        retire_slot_buffer(available);
    return available;
}

int andromarchy_send_virgl_frame(const char *path, GLuint source, GLsizei width, GLsizei height)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    size_t length = strlen(path);
    if (width <= 0 || height <= 0 || length >= sizeof(address.sun_path))
        return -1;
    if (access(path, F_OK) != 0)
        return -1;
    struct frame_slot *slot = find_slot(width, height);
    if (!slot)
        return -1;
    memcpy(address.sun_path, path, length + 1);

    const AHardwareBuffer_Desc desc = {
        .width = width, .height = height, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
    };
    bool reused = slot->buffer != NULL;
    if (!reused && AHardwareBuffer_allocate(&desc, &slot->buffer) != 0)
        return -1;

    int fence = blit_to_buffer(source, width, height, slot);
    int socket_fd = -1;
    if (fence >= 0) {
        // Start the handoff after the buffer and fence are ready to send.
        socket_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        int result = -1;
        if (socket_fd >= 0 && connect(socket_fd, (struct sockaddr *)&address, sizeof(address)) == 0) {
            result = AHardwareBuffer_sendHandleToUnixSocket(slot->buffer, socket_fd);
            if (result == 0)
                result = send_fence(socket_fd, fence);
        }
        close(fence);
        if (result == 0) {
            slot->connection = socket_fd;
            static bool reported_reuse;
            if (reused && !reported_reuse) {
                reported_reuse = true;
                fputs("Andromarchy frame: reused a released Android hardware buffer\n", stderr);
            }
            return 0;
        }
    }
    // Retire the slot when it cannot be tracked through a complete handoff.
    retire_slot_buffer(slot);
    if (socket_fd >= 0)
        close(socket_fd);
    return -1;
}
