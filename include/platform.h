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
#ifdef __cplusplus
}
#endif
