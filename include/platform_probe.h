// SPDX-License-Identifier: MIT
#ifndef PS3NX2_PLATFORM_PROBE_H
#define PS3NX2_PLATFORM_PROBE_H
#include <stddef.h>
#include <stdio.h>

typedef struct {
    size_t pointer_bits;
    int little_endian;
    size_t heap_bytes;
    int heap_ok;
    int atomic64_ok;
    int atomic64_lock_free;
    int clock_ok;
    int thread_create_error;
    int thread_join_error;
    int thread_ok;
} PlatformProbe;

PlatformProbe platform_probe_run(void);
int platform_probe_ok(const PlatformProbe *probe);
void platform_probe_print(FILE *out, const PlatformProbe *probe);
#endif
