// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

// Private dispatch numbers used by the static linker, not PS3 syscall IDs.
enum { GCM_INIT=0x7000, GCM_CONFIG, GCM_BUFFER, GCM_FLIP, GCM_MODE,
       GCM_STATUS, GCM_RESET, GCM_WAIT, PAD_INIT, PAD_READ, PAD_END,
       AUDIO_INIT, AUDIO_QUIT, AUDIO_OPEN, AUDIO_START, AUDIO_STOP, AUDIO_CLOSE, AUDIO_ADD,
       AUDIO_ADD2, AUDIO_ADD6, PAD_INFO2, GCM_TO_OFFSET, GCM_TO_ADDRESS, GCM_CURRENT, GCM_CALLBACK,
       LIBC_SET, LIBC_COPY, LIBC_MOVE, LIBC_COMPARE,
       // Internal services reached through shared veneers.
       H_CALLBACK_RETURN=0x7030, H_THREAD_RETURN,
       // Runtime library and system modules, numbered by tools/gen_hle.py.
#include "hle_ids.inc"
};

typedef struct {
    int connected;
    uint16_t buttons;                 // as the buttons callback
    uint32_t sticks;                  // RX, RY, LX, LY bytes, RX on top
    uint8_t pressure[12];             // right left up down triangle circle cross square L1 R1 L2 R2, zero follows the button
    uint16_t sensor[4];               // acceleration X Y Z and gyro, zero selects the rest position
} GuestPad;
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
    int virtual_demos;                // programs without an SDK version keep virtual time, their results depend on it
    uint64_t (*wall)(void *);         // microseconds, only to measure the run
    void (*idle)(void *,uint32_t);    // sleep while every guest thread waits
    int (*poll)(void *);              // return 0 to stop a running guest
    // Optional. Up to seven controllers, instead of buttons and sticks.
    int (*pad)(void *,unsigned port,GuestPad *);
    void (*rumble)(void *,unsigned port,int small,uint8_t large);
    // Optional. Shows a message and returns 1 for OK or yes, 2 for no, 3 for back, -1 while it stays open.
    int (*dialog)(void *,uint32_t type,const char *text);
    // Optional. Edits UTF-16 text of at most `longest` characters. Returns 0 when the user cancels.
    int (*keyboard)(void *,const uint16_t *message,uint16_t *text,unsigned longest);
    void (*tty)(void *,const char *,size_t); // everything the title prints. The report keeps the first 2 KiB
    int network;                      // sockets may leave this machine. Otherwise loopback only
    uint32_t vram;                    // local memory in bytes, 64 MiB when zero
    unsigned ppu_lanes;               // host threads besides the first that run guest PPU threads. Needs a clock
    int firmware;                     // prefer decrypted modules in the user's dev_flash to the host's own
    struct GpuDevice *(*gpu)(void);   // creates the GPU backend, NULL draws on the reference rasterizer
    unsigned gpu_fps,gpu_scale_least; // dynamic resolution: frames per second to reach, zero never changes it; lowest percentage
    unsigned gpu_scale;               // internal resolution in percent, zero means 100
    int (*present_rgba)(void *,const uint8_t *,unsigned width,unsigned height); // frames at internal resolution
    // Direct presentation: the GPU device shows frames itself. frame returns the options for the next one and runs on
    // the thread that presents. present and present_rgba stay as the fallback when the device has no screen.
    const struct GpuPresent *(*frame)(void *,unsigned width,unsigned height);
    void (*shown)(void *);            // after each of them
    int ppu_interpreter;              // predecoded blocks without native code
    int spu_interpreter;              // no translated SPU code
    unsigned spu_workers;             // host threads for SPUs; 0 runs them in turns, repeatably
    int rsx_thread;                   // the RSX draws and presents on its own thread; present then runs there
    int audio_thread;                 // with a clock: mix on a separate thread, audio then runs there
    uint64_t watchdog_us;             // stop a guest that shows no activity for this long, zero never
    unsigned volume;                  // percent, zero means 100. 1 is silence for all practical purposes
    const char *storage;              // host directory with dev_hdd0, for tests
} GuestIO;

static inline uint32_t guest_rgba(const uint8_t *p) {
    return 0xff000000u|((uint32_t)p[3]<<16)|((uint32_t)p[2]<<8)|p[1];
}
