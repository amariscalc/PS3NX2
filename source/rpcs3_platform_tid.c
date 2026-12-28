// SPDX-License-Identifier: MIT
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#if defined(__SWITCH__)
#include <switch.h>
uint64_t ps3nx2_main_tid(void) {
    u64 tid = 0;
    if (R_FAILED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) return 0;
    return tid;
}
#elif defined(__linux__)
#include <unistd.h>
uint64_t ps3nx2_main_tid(void) {
    return (uint64_t)gettid();
}
#elif defined(__APPLE__)
#include <pthread.h>
uint64_t ps3nx2_main_tid(void) {
    uint64_t tid = 0;
    return pthread_threadid_np(NULL, &tid) == 0 ? tid : 0;
}
#else
// The decoder itself does not consume the main thread ID.
// Do not claim an OS thread ID on unsupported host platforms.
uint64_t ps3nx2_main_tid(void) { return 0; }
#endif
