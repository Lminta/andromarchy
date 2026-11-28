#ifndef ANDROMARCHY_GPU_DESKTOP_H
#define ANDROMARCHY_GPU_DESKTOP_H

#include <stdint.h>

/* Counts SHM frame commits while the Android GPU layer is presenting. */
uint64_t andromarchy_skipped_software_frames(void);

#endif
