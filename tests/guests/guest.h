// SPDX-License-Identifier: MIT
// Shared support for the compiled guest laboratories.
#pragma once
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32; typedef int16_t s16; typedef int64_t s64;
#define EA(p) ((u32)(u64)(p))
#define CHECK(cond) do { if (!(cond)) { _sys_printf("FAIL %s line %d\n",__FILE_NAME__,__LINE__); return __LINE__; } } while (0)
#define ALIGN(n) __attribute__((aligned(n)))
extern int _sys_printf(const char *,...);
extern void *_sys_memset(void *,int,u32);
extern void *_sys_memcpy(void *,const void *,u32);
extern u64 sys_time_get_system_time(void);
extern s32 sys_ppu_thread_create(u64 *,void *,u64,s32,u32,u64,const char *);
extern void sys_ppu_thread_exit(u64);
static inline u64 lv2(u64 id,u64 a,u64 b,u64 c,u64 d,u64 e,u64 f) {
    register u64 r11 __asm__("r11")=id; register u64 r3 __asm__("r3")=a; register u64 r4 __asm__("r4")=b; register u64 r5 __asm__("r5")=c;
    register u64 r6 __asm__("r6")=d; register u64 r7 __asm__("r7")=e; register u64 r8 __asm__("r8")=f;
    __asm__ volatile("sc":"+r"(r11),"+r"(r3),"+r"(r4),"+r"(r5),"+r"(r6),"+r"(r7),"+r"(r8)::"r0","r9","r10","r12","ctr","lr","cr0","cr1","cr5","cr6","cr7","xer","memory");
    return r3;
}
static inline u32 queue_receive(u32 queue,u64 *event,u64 timeout) {
    register u64 r11 __asm__("r11")=130; register u64 r3 __asm__("r3")=queue; register u64 r4 __asm__("r4")=0;
    register u64 r5 __asm__("r5")=timeout; register u64 r6 __asm__("r6")=0; register u64 r7 __asm__("r7")=0;
    __asm__ volatile("sc":"+r"(r11),"+r"(r3),"+r"(r4),"+r"(r5),"+r"(r6),"+r"(r7)::"r0","r8","r9","r10","r12","ctr","lr","cr0","cr1","cr5","cr6","cr7","xer","memory");
    event[0]=r4; event[1]=r5; event[2]=r6; event[3]=r7;
    return (u32)r3;
}
// Function descriptors with the 32 bit layout LV2 expects.
static inline void descriptor(u32 *out,const void *function) { const u64 *o=(const u64*)function; out[0]=(u32)o[0]; out[1]=(u32)o[1]; }
