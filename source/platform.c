// SPDX-License-Identifier: MIT
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "platform.h"
#include <time.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

// timespec_get is declared by newlib but has no implementation in devkitA64.
PlatformTime platform_wall_time(void) {
    struct timespec t={0};
#ifdef __SWITCH__
    u64 now=0;
    if (R_SUCCEEDED(timeGetCurrentTime(TimeType_Default,&now))) return (PlatformTime){now,0};
#endif
    if (clock_gettime(CLOCK_REALTIME,&t)) return (PlatformTime){0,0};
    return (PlatformTime){(uint64_t)t.tv_sec,(uint32_t)t.tv_nsec};
}
uint64_t platform_microseconds(void) {
#ifdef __SWITCH__
    return armTicksToNs(armGetSystemTick())/1000;
#else
    struct timespec t={0};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000+(uint64_t)t.tv_nsec/1000;
#endif
}
void platform_sleep(uint32_t us) {
#ifdef __SWITCH__
    svcSleepThread((s64)us*1000);
#else
    struct timespec t={(time_t)(us/1000000),(long)(us%1000000)*1000};
    nanosleep(&t,NULL);
#endif
}
#if defined(__aarch64__)
uint64_t platform_float_mode(unsigned rounding,int flush) {
    static const unsigned char mode[]={0,3,1,2};
    uint64_t old;
    __asm__ volatile("mrs %0, fpcr":"=r"(old));
    return (old&~UINT64_C(0x1c00000))|(uint64_t)mode[rounding&3]<<22|(flush?UINT64_C(1)<<24:0);
}
uint64_t platform_float_enter(unsigned rounding,int flush) {
    uint64_t old,next=platform_float_mode(rounding,flush);
    __asm__ volatile("mrs %0, fpcr":"=r"(old));
    if (next!=old) __asm__ volatile("msr fpcr, %0"::"r"(next));
    return old;
}
void platform_float_leave(uint64_t old) { __asm__ volatile("msr fpcr, %0"::"r"(old)); }
#elif defined(__x86_64__)
uint64_t platform_float_mode(unsigned rounding,int flush) { (void)rounding; (void)flush; return 0; } // no native code here
uint64_t platform_float_enter(unsigned rounding,int flush) {
    static const unsigned char mode[]={0,3,2,1};
    uint32_t old=__builtin_ia32_stmxcsr();
    __builtin_ia32_ldmxcsr((old&~0xe040u)|(uint32_t)mode[rounding&3]<<13|(flush?0x8040u:0));
    return old;
}
void platform_float_leave(uint64_t old) { __builtin_ia32_ldmxcsr((uint32_t)old); }
#else
#error "Add rounding control for this architecture"
#endif
