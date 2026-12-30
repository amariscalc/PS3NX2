// SPDX-License-Identifier: MIT
// PPULANES: guest PPU threads that compute at the same time. The results have to be those of one thread, and the
// time shows how many ran at once. Threads meet in atomics, a spin barrier, a mutex and thread-local data.
#include "guest.h"
enum { MOST=4, ROUNDS=600000, STEPS=400 };
static volatile u32 result[MOST],mutex_word,counter ALIGN(128),gate ALIGN(128),phase ALIGN(128),arrived ALIGN(128),bad; static u32 lock[6] ALIGN(8);
extern s32 sys_lwmutex_create(void *,void *),sys_lwmutex_lock(void *,u64),sys_lwmutex_unlock(void *),sys_lwmutex_destroy(void *);
static u32 add(volatile u32 *p,u32 n) {
    u32 v,c;
    do __asm__ volatile("lwarx %0,0,%2\n add %0,%0,%3\n stwcx. %0,0,%2\n mfcr %1":"=&r"(v),"=&r"(c):"r"(p),"r"(n):"cr0","memory"); while (!(c>>29&1));
    return v;
}
static u32 work(u32 seed) { u32 x=seed; for (u32 i=0;i<ROUNDS;i++) { x^=x<<13; x^=x>>17; x^=x<<5; x+=i; } return x; }
static u32 expected[MOST],threads;
static void compute(u64 k) { while (!gate) {} result[k]=work((u32)k+1); sys_ppu_thread_exit(0); }
static void meet(u64 k) { // a barrier in guest code, plus a counter behind a mutex
    for (u32 i=0;i<STEPS;i++) {
        u32 now=phase;
        add(&counter,1);
        sys_lwmutex_lock(lock,0); ++mutex_word; sys_lwmutex_unlock(lock);
        if (add(&arrived,1)==threads) { if (counter!=(i+1)*threads) bad=1; arrived=0; __asm__ volatile("lwsync":::"memory"); phase=now+1; }
        else for (u32 spin=0;phase==now;) if (++spin==200) { spin=0; lv2(43,0,0,0,0,0,0); }
    }
    (void)k; sys_ppu_thread_exit(0);
}
static u32 run(void (*fn)(u64),u32 n) {
    static u32 opd[2]; descriptor(opd,(const void*)fn);
    u64 id[MOST],ret; u32 t0;
    threads=n; gate=0;
    for (u32 k=0;k<n;k++) if (sys_ppu_thread_create(id+k,opd,k,1000,0x4000,1,"lane")) return 0;
    t0=(u32)sys_time_get_system_time(); gate=1;
    for (u32 k=0;k<n;k++) lv2(44,id[k],(u64)&ret,0,0,0,0);
    return (u32)sys_time_get_system_time()-t0;
}
int main(void) {
    u32 attr[4]={2,16,0,0}; u32 time[MOST+1]={0};
    CHECK(!sys_lwmutex_create(lock,attr));
    for (u32 k=0;k<MOST;k++) expected[k]=work(k+1);
    for (u32 n=1;n<=MOST;n<<=1) { for (u32 k=0;k<MOST;k++) result[k]=0; time[n]=run(compute,n); for (u32 k=0;k<n;k++) CHECK(result[k]==expected[k]); }
    for (u32 n=2;n<=MOST;n<<=1) { counter=phase=arrived=mutex_word=0; run(meet,n); CHECK(!bad && counter==n*STEPS && mutex_word==n*STEPS); }
    CHECK(!sys_lwmutex_destroy(lock));
    _sys_printf("PPULANES 1, 2, 4 threads: %u, %u, %u us, 400 barriers, atomics and a mutex\n",time[1],time[2],time[4]);
    return 42;
}
