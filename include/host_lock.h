// SPDX-License-Identifier: MIT
// Small locks for state shared by the emulation threads. Holders never block for long.
#pragma once
#include <stdint.h>
#include "platform.h"
typedef struct { uint32_t owner,want,depth; } HostLock; // owner: 0 free, else the tag of a thread
static inline void host_relax(void) {
#if defined(__aarch64__)
    __asm__ volatile("yield");
#elif defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}
static inline int host_try(HostLock *l,uint32_t tag) {
    uint32_t free=0;
    if (__atomic_load_n(&l->owner,__ATOMIC_RELAXED)==tag) { ++l->depth; return 1; }
    if (!__atomic_compare_exchange_n(&l->owner,&free,tag,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) return 0;
    l->depth=1;
    return 1;
}
static inline void host_lock(HostLock *l,uint32_t tag) { // want lets a busy holder give way
    if (host_try(l,tag)) return;
    __atomic_add_fetch(&l->want,1,__ATOMIC_RELAXED);
    for (unsigned n=0;!host_try(l,tag);n++) if (n<200) host_relax(); else platform_sleep(n<400?0:20);
    __atomic_sub_fetch(&l->want,1,__ATOMIC_RELAXED);
}
static inline void host_unlock(HostLock *l) { if (!--l->depth) __atomic_store_n(&l->owner,0,__ATOMIC_RELEASE); }
// One bit locks for the 128 byte lines that atomic guest instructions update.
extern uint32_t host_lines[1024];
static inline uint32_t *host_line(uint64_t ea) { return host_lines+((ea>>7)*2654435761u>>22&1023); }
static inline uint32_t *line_lock(uint64_t ea) {
    uint32_t *l=host_line(ea);
    for (unsigned n=0;__atomic_exchange_n(l,1,__ATOMIC_ACQUIRE);n++) if (n<100) host_relax(); else platform_sleep(0);
    return l;
}
// Counts successful atomic updates, so that a value that changes and changes back still loses a reservation.
extern uint32_t host_updates[1024];
static inline uint32_t line_version(uint64_t ea) { return __atomic_load_n(host_updates+(host_line(ea)-host_lines),__ATOMIC_ACQUIRE); }
static inline void line_updated(const uint32_t *l) { __atomic_add_fetch(host_updates+(l-host_lines),1,__ATOMIC_ACQ_REL); }
static inline void line_unlock(uint32_t *l) { __atomic_store_n(l,0,__ATOMIC_RELEASE); }
