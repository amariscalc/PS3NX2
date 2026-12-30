// SPDX-License-Identifier: MIT
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "platform.h"
#include <pthread.h>
#include <stdlib.h>
#include <sched.h>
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
    svcSleepThread((s64)us*1000); // zero yields
#else
    if (!us) { sched_yield(); return; }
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


uint32_t host_lines[1024],host_updates[1024];
#ifdef __SWITCH__
struct PlatformThread { Thread thread; void (*fn)(void *); void *arg; };
static void run_thread(void *user) { PlatformThread *t=user; t->fn(t->arg); }
static u64 allowed_cores(void) { u64 mask=0; svcGetInfo(&mask,InfoType_CoreMask,CUR_PROCESS_HANDLE,0); return mask; }
unsigned platform_cores(void) { unsigned n=(unsigned)__builtin_popcountll(allowed_cores()); return n?n:1; }
PlatformThread *platform_thread_stack(void (*fn)(void *),void *arg,unsigned spare,PlatformPriority priority,size_t stack) {
    // 0x3b is the priority Horizon slices preemptively, so compute threads may share a core.
    static const int level[]={0x2a,0x2c,0x3b};
    u64 mask=allowed_cores()&~(UINT64_C(1)<<svcGetCurrentProcessorNumber());
    unsigned n=(unsigned)__builtin_popcountll(mask);
    int core=-2;
    if (n) { for (spare%=n;spare;spare--) mask&=mask-1; core=__builtin_ctzll(mask); }
    PlatformThread *t=calloc(1,sizeof *t);
    if (!t) return NULL;
    t->fn=fn; t->arg=arg;
    if (R_SUCCEEDED(threadCreate(&t->thread,run_thread,t,NULL,stack,level[priority],core)) || R_SUCCEEDED(threadCreate(&t->thread,run_thread,t,NULL,stack,0x2c,core))) {
        if (R_SUCCEEDED(threadStart(&t->thread))) return t;
        threadClose(&t->thread);
    }
    free(t);
    return NULL;
}
void platform_join(PlatformThread *t) { if (t) { threadWaitForExit(&t->thread); threadClose(&t->thread); free(t); } }
#else
struct PlatformThread { pthread_t thread; void (*fn)(void *); void *arg; };
static void *run_thread(void *user) { PlatformThread *t=user; t->fn(t->arg); return NULL; }
unsigned platform_cores(void) { long n=sysconf(_SC_NPROCESSORS_ONLN); return n<1?1:(unsigned)n; }
PlatformThread *platform_thread_stack(void (*fn)(void *),void *arg,unsigned spare,PlatformPriority priority,size_t stack) {
    (void)spare; (void)priority;
    PlatformThread *t=calloc(1,sizeof *t);
    if (!t) return NULL;
    t->fn=fn; t->arg=arg;
    pthread_attr_t a;
    pthread_attr_init(&a); pthread_attr_setstacksize(&a,stack<8u<<20?8u<<20:stack);
    int failed=pthread_create(&t->thread,&a,run_thread,t);
    pthread_attr_destroy(&a);
    if (failed) { free(t); return NULL; }
    return t;
}
void platform_join(PlatformThread *t) { if (t) { pthread_join(t->thread,NULL); free(t); } }
#endif
static struct {
    pthread_mutex_t lock; pthread_cond_t work,idle;
    unsigned made,next,count,running,round; int quit;
    void (*fn)(void *,unsigned); void *arg;
    PlatformThread *thread[PLATFORM_WORKERS];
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
static void entry(void *unused) { (void)unused; work(); }
unsigned platform_parallel_width(void) { unsigned n=platform_cores(); return n>PLATFORM_WORKERS+1?PLATFORM_WORKERS+1:n; }
void platform_parallel(void (*fn)(void *,unsigned),void *arg,unsigned count) {
    if (count<2) { if (count) fn(arg,0); return; }
    pthread_mutex_lock(&pool.lock);
    unsigned width=platform_parallel_width();
    while (pool.made<PLATFORM_WORKERS && pool.made+1<width && pool.made+1<count && (pool.thread[pool.made]=platform_thread(entry,NULL,pool.made,PLATFORM_COMPUTE))) ++pool.made;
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
    for (unsigned i=0;i<n;i++) platform_join(pool.thread[i]);
    pool.made=0; pool.quit=0;
}
