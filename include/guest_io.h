// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Private dispatch numbers used by the static linker, not PS3 syscall IDs.
enum { GCM_INIT=0x7000, GCM_CONFIG, GCM_BUFFER, GCM_FLIP, GCM_MODE,
       GCM_STATUS, GCM_RESET, GCM_WAIT, PAD_INIT, PAD_READ, PAD_END,
       AUDIO_INIT, AUDIO_QUIT, AUDIO_OPEN, AUDIO_START, AUDIO_STOP, AUDIO_CLOSE, AUDIO_ADD,
       AUDIO_ADD2, AUDIO_ADD6, PAD_INFO2, GCM_TO_OFFSET, GCM_TO_ADDRESS, GCM_CURRENT,
       LIBC_SET, LIBC_COPY, LIBC_MOVE, LIBC_COMPARE,
       // Internal services reached through shared veneers.
       H_CALLBACK_RETURN=0x7030, H_THREAD_RETURN,
       // Runtime library and system modules, numbered by tools/gen_hle.py.
#include "hle_ids.inc"
};

typedef struct {
    void *user;
    // The guest owns the BE XRGB pixels until the callback returns.
    int (*present)(void *,const uint8_t *,unsigned,unsigned,unsigned);
    uint16_t (*buttons)(void *);
    int (*audio)(void *,const int16_t *);
    // Packed bytes in CellPadData order: RX, RY, LX, LY.
    uint32_t (*sticks)(void *);
    // Optional. Zero budget keeps the one million instruction test limit.
    uint64_t budget;
    int unbounded;                    // lift the per-run work limits as well
    uint64_t (*clock)(void *);        // microseconds. NULL selects virtual time
    void (*idle)(void *,uint32_t);    // sleep while every guest thread waits
    int (*poll)(void *);              // return 0 to stop a running guest
} GuestIO;

static inline uint32_t guest_rgba(const uint8_t *p) {
    return 0xff000000u|((uint32_t)p[3]<<16)|((uint32_t)p[2]<<8)|p[1];
}
