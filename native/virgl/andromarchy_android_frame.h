#ifndef ANDROMARCHY_ANDROID_FRAME_H
#define ANDROMARCHY_ANDROID_FRAME_H

int andromarchy_send_virgl_frame(const char *path, unsigned framebuffer, int width, int height);
void andromarchy_reset_virgl_frames(void);

#endif
