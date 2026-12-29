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
       // Runtime library and system modules, in tools/gen_hle.py order.
       H_SYS_INITIALIZE_TLS=0x7040,
       H_SYS_PROCESS_IS_STACK,
       H_SYS_TIME_GET_SYSTEM_TIME,
       H_SYS_LWMUTEX_CREATE,
       H_SYS_LWMUTEX_DESTROY,
       H_SYS_LWMUTEX_LOCK,
       H_SYS_LWMUTEX_TRYLOCK,
       H_SYS_LWMUTEX_UNLOCK,
       H_SYS_LWCOND_CREATE,
       H_SYS_LWCOND_DESTROY,
       H_SYS_LWCOND_WAIT,
       H_SYS_LWCOND_SIGNAL,
       H_SYS_LWCOND_SIGNAL_ALL,
       H_SYS_LWCOND_SIGNAL_TO,
       H_SYS_PPU_THREAD_CREATE,
       H_SYS_PPU_THREAD_GET_ID,
       H_SYS_PPU_THREAD_EXIT,
       H_SYS_PPU_THREAD_ONCE,
       H_SYS_SPINLOCK_INITIALIZE,
       H_SYS_SPINLOCK_LOCK,
       H_SYS_SPINLOCK_TRYLOCK,
       H_SYS_SPINLOCK_UNLOCK,
       H_SYS_HEAP_CREATE_HEAP,
       H_SYS_HEAP_DELETE_HEAP,
       H_SYS_HEAP_MALLOC,
       H_SYS_HEAP_MEMALIGN,
       H_SYS_HEAP_FREE,
       H_SYS_MALLOC,
       H_SYS_MEMALIGN,
       H_SYS_FREE,
       H_SYS_STRLEN,
       H_SYS_STRCPY,
       H_SYS_STRNCPY,
       H_SYS_STRCAT,
       H_SYS_STRNCAT,
       H_SYS_STRCMP,
       H_SYS_STRNCMP,
       H_SYS_STRCHR,
       H_SYS_STRRCHR,
       H_SYS_STRNCASECMP,
       H_SYS_MEMCHR,
       H_SYS_TOLOWER,
       H_SYS_TOUPPER,
       H_SYS_PRINTF,
       H_SYS_SPRINTF,
       H_SYS_SNPRINTF,
       H_SYS_VPRINTF,
       H_SYS_VSPRINTF,
       H_SYS_VSNPRINTF,
       H_CONSOLE_PUTC,
       H_CONSOLE_WRITE,
       H_SYS_PRX_LOAD_MODULE,
       H_SYS_PRX_START_MODULE,
       H_SYS_PRX_STOP_MODULE,
       H_SYS_PRX_UNLOAD_MODULE,
       H_SYS_PRX_GET_MODULE_ID_BY_NAME,
       H_SYS_PRX_GET_MODULE_ID_BY_ADDRESS,
       H_SYS_PRX_GET_MY_MODULE_ID,
       H_SYS_MMAPPER_ALLOCATE_MEMORY,
       H_SYS_MMAPPER_FREE_MEMORY,
       H_SYS_MMAPPER_MAP_MEMORY,
       H_SYS_MMAPPER_UNMAP_MEMORY,
       H_CELLSYSMODULEINITIALIZE,
       H_CELLSYSMODULEFINALIZE,
       H_CELLSYSMODULELOADMODULE,
       H_CELLSYSMODULEUNLOADMODULE,
       H_CELLSYSMODULEISLOADED,
       H_CELLSYSUTILREGISTERCALLBACK,
       H_CELLSYSUTILUNREGISTERCALLBACK,
       H_CELLSYSUTILCHECKCALLBACK,
       H_CELLSYSUTILGETSYSTEMPARAMINT,
       H_CELLVIDEOOUTGETSTATE,
       H_CELLVIDEOOUTGETRESOLUTION,
       H_CELLVIDEOOUTCONFIGURE,
       H_CELLVIDEOOUTGETRESOLUTIONAVAILABILITY };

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
