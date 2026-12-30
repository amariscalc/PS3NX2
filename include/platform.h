// SPDX-License-Identifier: MIT
// Host services the portable core depends on. Everything outside ISO C that the
// core needs goes through here, so Linux and libounce builds share one source.
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint64_t seconds; uint32_t nanoseconds; } PlatformTime;
PlatformTime platform_wall_time(void);  // UTC
uint64_t platform_microseconds(void);   // monotonic
void platform_sleep(uint32_t microseconds);
// Rounding control of the calling thread: 0 nearest, 1 zero, 2 +inf, 3 -inf.
// flush also treats single and double denormals as zero.
uint64_t platform_float_enter(unsigned rounding,int flush);
// The control value platform_float_enter would select.
uint64_t platform_float_mode(unsigned rounding,int flush);
void platform_float_leave(uint64_t saved);
// Long lived threads. spare picks one of the cores the caller does not use, in turn.
typedef enum { PLATFORM_AUDIO, PLATFORM_DEVICE, PLATFORM_COMPUTE } PlatformPriority;
typedef struct PlatformThread PlatformThread;
PlatformThread *platform_thread_stack(void (*fn)(void *),void *arg,unsigned spare,PlatformPriority,size_t stack);
static inline PlatformThread *platform_thread(void (*fn)(void *),void *arg,unsigned spare,PlatformPriority p) { return platform_thread_stack(fn,arg,spare,p,1u<<20); }
void platform_join(PlatformThread *);
unsigned platform_cores(void);           // cores this process may use, at least 1
// Runs fn(arg, 0 .. count-1) on the calling thread and helpers on other cores, and waits.
// Helpers stay parked between calls until platform_parallel_stop.
enum { PLATFORM_WORKERS=6 };
unsigned platform_parallel_width(void);  // useful count, at least 1
void platform_parallel(void (*fn)(void *,unsigned),void *arg,unsigned count);
void platform_parallel_stop(void);
#ifdef __cplusplus
}
#endif
