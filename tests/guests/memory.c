// SPDX-License-Identifier: MIT
// Memory Stress Lab: heaps, LV2 blocks, shared pages, exhaustion and recovery, threads that contend for locks.
#include "guest.h"
extern void *_sys_malloc(u32),*_sys_memalign(u32,u32); extern void _sys_free(void *);
extern s32 sys_lwmutex_create(void *,void *),sys_lwmutex_lock(void *,u64),sys_lwmutex_unlock(void *),sys_lwmutex_destroy(void *);
static u8 *block[400]; static u32 size[400]; static u32 lock[6] ALIGN(8); static volatile u32 shared; static u32 finished;
static u32 seed=99; static u32 rnd(void) { return seed=seed*1664525u+1013904223u,seed>>8; }
static void worker(u64 arg) { for (u32 i=0;i<400;i++) { sys_lwmutex_lock(lock,0); u32 v=shared; if (i%16==arg) lv2(43,0,0,0,0,0,0); shared=v+1; sys_lwmutex_unlock(lock); } sys_lwmutex_lock(lock,0); ++finished; sys_lwmutex_unlock(lock); sys_ppu_thread_exit(0); }
static u32 entry[2] ALIGN(8);
int main(void) {
    u32 peak=0,held=0;
    for (u32 round=0;round<6000;round++) { // random sizes, contents checked before release
        u32 i=rnd()%400;
        if (block[i]) { for (u32 k=0;k<size[i];k+=61) CHECK(block[i][k]==(u8)(i+k)); held-=size[i]; _sys_free(block[i]); block[i]=0; }
        else { size[i]=1+rnd()%(round%50?6000:120000); block[i]=round&1?_sys_malloc(size[i]):_sys_memalign(128,size[i]); CHECK(block[i] && ((round&1) || !((u64)block[i]&127))); for (u32 k=0;k<size[i];k+=61) block[i][k]=(u8)(i+k); held+=size[i]; if (held>peak) peak=held; }
    }
    for (u32 i=0;i<400;i++) if (block[i]) _sys_free(block[i]);
    // LV2 blocks until the console's memory ends, then everything back and again
    static u32 pages[300]; u32 total[2]={0};
    for (u32 pass=0;pass<2;pass++) {
        u32 n=0; s32 rc=0;
        while (n<300 && !(rc=(s32)lv2(348,0x100000,0x400,(u64)(pages+n),0,0,0))) { *(u32*)(u64)pages[n]=n; ++n; }
        total[pass]=n; CHECK(n>100 && (u32)rc==0x80010004u);
        for (u32 i=0;i<n;i++) CHECK(*(u32*)(u64)pages[i]==i && !lv2(349,pages[i],0,0,0,0,0));
    }
    CHECK(total[0]==total[1]);
    CHECK((u32)lv2(349,0x30000,0,0,0,0,0)==0x80010002u); // not an allocation
    u32 attr[4]={2,16,0,0}; CHECK(!sys_lwmutex_create(lock,attr));
    u64 id[6];
    descriptor(entry,(const void*)worker);
    for (u32 i=0;i<6;i++) CHECK(!sys_ppu_thread_create(id+i,entry,i,1000+(s32)i,16384,1,"worker"));
    for (u32 i=0;i<6;i++) { u64 v; CHECK(!lv2(44,id[i],(u64)&v,0,0,0,0)); }
    CHECK(shared==2400 && finished==6 && !sys_lwmutex_destroy(lock));
    _sys_printf("MEMORY 6000 heap operations, peak %d KiB, %d MiB from LV2 twice, 6 threads",(int)(peak>>10),(int)total[0]);
    return 42;
}
