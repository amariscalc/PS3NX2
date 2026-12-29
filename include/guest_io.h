// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Private dispatch numbers used by the static linker, not PS3 syscall IDs.
enum { GCM_INIT=0x7000, GCM_CONFIG, GCM_BUFFER, GCM_FLIP, GCM_MODE,
       GCM_STATUS, GCM_RESET, GCM_WAIT, PAD_INIT, PAD_READ, PAD_END,
       AUDIO_INIT, AUDIO_QUIT, AUDIO_OPEN, AUDIO_START, AUDIO_STOP, AUDIO_CLOSE, AUDIO_ADD,
       AUDIO_ADD2, AUDIO_ADD6, PAD_INFO2, GCM_TO_OFFSET, GCM_TO_ADDRESS, GCM_CURRENT,
       LIBC_SET, LIBC_COPY, LIBC_MOVE, LIBC_COMPARE };

typedef struct {
    void *user;
    // The guest owns the BE XRGB pixels until the callback returns.
    int (*present)(void *,const uint8_t *,unsigned,unsigned,unsigned);
    uint16_t (*buttons)(void *);
    int (*audio)(void *,const int16_t *);
    // Packed bytes in CellPadData order: RX, RY, LX, LY.
    uint32_t (*sticks)(void *);
} GuestIO;

static inline uint32_t guest_rgba(const uint8_t *p) {
    return 0xff000000u|((uint32_t)p[3]<<16)|((uint32_t)p[2]<<8)|p[1];
}
