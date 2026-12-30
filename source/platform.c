// SPDX-License-Identifier: MIT
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "platform.h"
#include <pthread.h>
#include <time.h>
#include <unistd.h>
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

static struct {
    pthread_mutex_t lock; pthread_cond_t work,idle;
    unsigned made,next,count,running,round; int quit;
    void (*fn)(void *,unsigned); void *arg;
#ifdef __SWITCH__
    Thread thread[PLATFORM_WORKERS];
#else
    pthread_t thread[PLATFORM_WORKERS];
#endif
} pool={.lock=PTHREAD_MUTEX_INITIALIZER,.work=PTHREAD_COND_INITIALIZER,.idle=PTHREAD_COND_INITIALIZER};
static void take(void) { // with the lock held: jobs until none is left
    while (pool.next<pool.count) {
        unsigned i=pool.next++;
        void (*fn)(void *,unsigned)=pool.fn; void *arg=pool.arg;
        pthread_mutex_unlock(&pool.lock);
        fn(arg,i);
        pthread_mutex_lock(&pool.lock);
        if (!--pool.running) pthread_cond_signal(&pool.idle);
    }
}
static void work(void) {
    unsigned seen=0;
    pthread_mutex_lock(&pool.lock);
    for (;;) {
        while (!pool.quit && seen==pool.round) pthread_cond_wait(&pool.work,&pool.lock);
        if (pool.quit) break;
        seen=pool.round;
        take();
    }
    pthread_mutex_unlock(&pool.lock);
}
#ifdef __SWITCH__
static void entry(void *unused) { (void)unused; work(); }
static int start(unsigned i,unsigned width) {
    (void)width;
    u64 mask=0;
    svcGetInfo(&mask,InfoType_CoreMask,CUR_PROCESS_HANDLE,0);
    mask&=~(UINT64_C(1)<<svcGetCurrentProcessorNumber());
    for (unsigned k=0;k<i && mask;k++) mask&=mask-1; // one helper per remaining core
    if (!mask) return 0;
    if (R_FAILED(threadCreate(pool.thread+i,entry,NULL,NULL,256<<10,0x2c,__builtin_ctzll(mask)))) return 0;
    if (R_SUCCEEDED(threadStart(pool.thread+i))) return 1;
    threadClose(pool.thread+i);
    return 0;
}
static void join(unsigned i) { threadWaitForExit(pool.thread+i); threadClose(pool.thread+i); }
unsigned platform_parallel_width(void) {
    u64 mask=0;
    svcGetInfo(&mask,InfoType_CoreMask,CUR_PROCESS_HANDLE,0);
    unsigned n=(unsigned)__builtin_popcountll(mask);
    return n<1?1:n>PLATFORM_WORKERS+1?PLATFORM_WORKERS+1:n;
}
#else
static void *entry(void *unused) { (void)unused; work(); return NULL; }
static int start(unsigned i,unsigned width) { return i+1<width && !pthread_create(pool.thread+i,NULL,entry,NULL); }
static void join(unsigned i) { pthread_join(pool.thread[i],NULL); }
unsigned platform_parallel_width(void) {
    long n=sysconf(_SC_NPROCESSORS_ONLN);
    return n<1?1:n>PLATFORM_WORKERS+1?PLATFORM_WORKERS+1:(unsigned)n;
}
#endif
void platform_parallel(void (*fn)(void *,unsigned),void *arg,unsigned count) {
    if (count<2) { if (count) fn(arg,0); return; }
    pthread_mutex_lock(&pool.lock);
    unsigned width=platform_parallel_width();
    while (pool.made<PLATFORM_WORKERS && pool.made+1<width && pool.made+1<count && start(pool.made,width)) ++pool.made;
    pool.fn=fn; pool.arg=arg; pool.next=0; pool.count=pool.running=count; ++pool.round;
    pthread_cond_broadcast(&pool.work);
    take();
    while (pool.running) pthread_cond_wait(&pool.idle,&pool.lock);
    pool.count=pool.next=0;
    pthread_mutex_unlock(&pool.lock);
}
void platform_parallel_stop(void) {
    pthread_mutex_lock(&pool.lock);
    unsigned n=pool.made;
    pool.quit=1;
    pthread_cond_broadcast(&pool.work);
    pthread_mutex_unlock(&pool.lock);
    for (unsigned i=0;i<n;i++) join(i);
    pool.made=0; pool.quit=0;
}
