// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include "platform_probe.h"

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

enum { HEAP_BYTES = 4 * 1024 * 1024, HEAP_STRIDE = 4096 };

static int probe_heap(void) {
    unsigned char *allocation = malloc(HEAP_BYTES);
    if (!allocation) return 0;
    volatile unsigned char *memory = allocation;
    for (size_t i = 0; i < HEAP_BYTES; i += HEAP_STRIDE)
        memory[i] = (unsigned char)((i / HEAP_STRIDE) ^ 0xa5u);
    memory[HEAP_BYTES - 1] = 0x5a;
    int ok = memory[HEAP_BYTES - 1] == 0x5a;
    for (size_t i = 0; i < HEAP_BYTES; i += HEAP_STRIDE)
        if (memory[i] != (unsigned char)((i / HEAP_STRIDE) ^ 0xa5u))
            ok = 0;
    free(allocation);
    return ok;
}

static int probe_monotonic_clock(void) {
    struct timespec before, after;
    if (clock_gettime(CLOCK_MONOTONIC, &before) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &after) != 0)
        return 0;
    return after.tv_sec > before.tv_sec ||
           (after.tv_sec == before.tv_sec && after.tv_nsec >= before.tv_nsec);
}

static void *probe_worker(void *arg) {
    return arg;
}

PlatformProbe platform_probe_run(void) {
    PlatformProbe p = {0};
    const uint16_t endian_marker = 1;
    p.pointer_bits = sizeof(void *) * CHAR_BIT;
    p.little_endian = *(const unsigned char *)&endian_marker == 1;
    p.heap_bytes = HEAP_BYTES;
    p.heap_ok = probe_heap();

    _Atomic uint64_t counter;
    atomic_init(&counter, UINT64_C(40));
    p.atomic64_lock_free = atomic_is_lock_free(&counter);
    uint64_t old = atomic_fetch_add_explicit(&counter, UINT64_C(2),
                                             memory_order_relaxed);
    p.atomic64_ok = old == 40 &&
        atomic_load_explicit(&counter, memory_order_relaxed) == 42;

    p.clock_ok = probe_monotonic_clock();

    // Static storage means the worker never retains a pointer into caller stack.
    static unsigned char token;
    pthread_t thread;
    p.thread_create_error = pthread_create(&thread, NULL, probe_worker, &token);
    if (p.thread_create_error == 0) {
        void *returned = NULL;
        p.thread_join_error = pthread_join(thread, &returned);
        p.thread_ok = p.thread_join_error == 0 && returned == &token;
        if (p.thread_join_error != 0)
            (void)pthread_detach(thread);
    }
    return p;
}

int platform_probe_ok(const PlatformProbe *p) {
    return p->pointer_bits == 64 && p->little_endian &&
           p->heap_ok && p->atomic64_ok &&
           p->clock_ok && p->thread_ok;
}

static const char *status(int ok) { return ok ? "PASS" : "FAIL"; }

void platform_probe_print(FILE *out, const PlatformProbe *p) {
    fprintf(out, "Host ABI: %zu-bit / %s endian [%s]\n", p->pointer_bits,
            p->little_endian ? "little" : "big",
            status(p->pointer_bits == 64 && p->little_endian));
    fprintf(out, "Heap: %zu KiB sampled [%s]\n", p->heap_bytes / 1024,
            status(p->heap_ok));
    fprintf(out, "Atomic u64: [%s], lock-free: %s\n", status(p->atomic64_ok),
            p->atomic64_lock_free ? "yes" : "no");
    fprintf(out, "Monotonic clock: [%s]\n", status(p->clock_ok));
    if (p->thread_create_error)
        fprintf(out, "POSIX thread create: FAIL (%d)\n", p->thread_create_error);
    else if (p->thread_join_error)
        fprintf(out, "POSIX thread join: FAIL (%d)\n", p->thread_join_error);
    else
        fprintf(out, "POSIX thread create/join: [%s]\n", status(p->thread_ok));
    fprintf(out, "Basic runtime checks: %s\n", status(platform_probe_ok(p)));
}
