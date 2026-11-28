/* Export a marked VirGL framebuffer to the Android presenter. */
#include "andromarchy_android_frame.h"
#include <android/hardware_buffer.h>
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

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

static int blit_to_buffer(GLuint source, GLsizei width, GLsizei height, AHardwareBuffer *buffer)
{
    EGLDisplay display = eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY ||
        !epoxy_has_egl_extension(display, "EGL_ANDROID_get_native_client_buffer") ||
        !epoxy_has_egl_extension(display, "EGL_ANDROID_image_native_buffer") ||
        !epoxy_has_egl_extension(display, "EGL_ANDROID_native_fence_sync"))
        return -1;

    EGLImageKHR image = eglCreateImageKHR(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                          eglGetNativeClientBufferANDROID(buffer), NULL);
    if (image == EGL_NO_IMAGE_KHR)
        return -1;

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
    glEGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER, image);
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
    eglDestroyImageKHR(display, image);
    return fence;
}

int andromarchy_send_virgl_frame(const char *path, GLuint source, GLsizei width, GLsizei height)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    size_t length = strlen(path);
    if (width <= 0 || height <= 0 || length >= sizeof(address.sun_path))
        return -1;
    memcpy(address.sun_path, path, length + 1);
    int socket_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (socket_fd < 0)
        return -1;
    if (connect(socket_fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
        close(socket_fd);
        return -1;
    }

    const AHardwareBuffer_Desc desc = {
        .width = width, .height = height, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
    };
    AHardwareBuffer *buffer = NULL;
    int result = AHardwareBuffer_allocate(&desc, &buffer);
    if (result == 0) {
        int fence = blit_to_buffer(source, width, height, buffer);
        result = -1;
        if (fence >= 0) {
            if (AHardwareBuffer_sendHandleToUnixSocket(buffer, socket_fd) == 0)
                result = send_fence(socket_fd, fence);
            close(fence);
        }
        AHardwareBuffer_release(buffer);
    }
    close(socket_fd);
    return result;
}
