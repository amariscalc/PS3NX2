// SPDX-License-Identifier: MIT
// MULTICORE: PPU threads, an SPU group, RSX and audio at the same time, tied together by the primitives of LV2.
#include "gcm.h"
extern const u8 crunch[];
extern s32 sys_spu_image_import(void *,const void *,u32),sys_spu_image_close(void *);
extern s32 sys_lwmutex_create(void *,void *),sys_lwmutex_lock(void *,u64),sys_lwmutex_unlock(void *),sys_lwmutex_destroy(void *),sys_lwcond_create(void *,void *,void *),sys_lwcond_wait(void *,u64),sys_lwcond_signal_all(void *),sys_lwcond_destroy(void *);
extern s32 cellAudioInit(void),cellAudioQuit(void),cellAudioPortOpen(void *,u32 *),cellAudioPortStart(u32),cellAudioPortStop(u32),cellAudioPortClose(u32),cellAudioGetPortConfig(u32,void *);
extern s32 cellAudioCreateNotifyEventQueue(u32 *,u64 *),cellAudioSetNotifyEventQueue(u64),cellAudioRemoveNotifyEventQueue(u64);
enum { ITEMS=600, ROWS=128, POINTS=256, FRAMES=48 };
static u32 lock[6] ALIGN(8),filled[2] ALIGN(8),emptied[2] ALIGN(8),ring[8]; static volatile u32 head,tail,stop,blocks;
static u32 taken[2],sum[2]; static volatile u32 atomic_word ALIGN(128); static u32 pixels[ROWS*POINTS] ALIGN(128),job[32] ALIGN(128);
static u32 semaphore[2],phases[4],barrier_count; static volatile u32 generation;
// A bounded queue between two producers and two consumers
static void producer(u64 k) {
    for (u32 i=0;i<ITEMS;i++) {
        sys_lwmutex_lock(lock,0);
        while (head-tail==8) sys_lwcond_wait(emptied,0);
        ring[head++&7]=(u32)k*100000+i+1;
        sys_lwcond_signal_all(filled); sys_lwmutex_unlock(lock);
    }
    sys_ppu_thread_exit(0);
}
static void consumer(u64 k) {
    for (;;) {
        sys_lwmutex_lock(lock,0);
        while (head==tail) sys_lwcond_wait(filled,0);
        u32 v=ring[tail++&7];
        sys_lwcond_signal_all(emptied); sys_lwmutex_unlock(lock);
        if (!v) break;
        ++taken[k]; sum[k]+=v;
    }
    sys_ppu_thread_exit(0);
}
// Two semaphores in turn: with one, a thread that is a round ahead could take the token of a slower one.
// Four threads advance in step: nobody may see another phase than its own or the next
static u32 torn;
static void stepper(u64 k) {
    for (u32 i=0;i<200;i++) {
        for (u32 t;;) { __asm__ volatile("lwarx %0,0,%1":"=r"(t):"r"(&atomic_word):"memory"); u32 cr; __asm__ volatile("addi %0,%0,1\n stwcx. %0,0,%2\n mfcr %1":"+b"(t),"=r"(cr):"r"(&atomic_word):"cr0","memory"); if (cr&0x20000000) break; }
        phases[k]=i; __asm__ volatile("lwsync":::"memory");
        u32 g=generation;
        if (__sync_add_and_fetch(&barrier_count,1)==4) {
            for (u32 q=0;q<4;q++) torn+=phases[q]!=i;
            barrier_count=0; __asm__ volatile("lwsync":::"memory"); ++generation; lv2(94,semaphore[i&1],3,0,0,0,0);
        } else { lv2(92,semaphore[i&1],0,0,0,0,0); torn+=generation==g; }
        __asm__ volatile("isync":::"memory");
    }
    sys_ppu_thread_exit(0);
}
static void music(u64 unused) {
    (void)unused; struct { u64 channels,blocks,attribute; u32 level,pad; } ALIGN(8) want={2,8,0,0,0}; struct { u32 index,status; u64 channels,blocks; u32 size,data; } ALIGN(8) got; u32 port=0,queue=0; u64 key=0,event[4]; float p=0;
    if (cellAudioInit() || cellAudioCreateNotifyEventQueue(&queue,&key) || cellAudioSetNotifyEventQueue(key) || cellAudioPortOpen(&want,&port) || cellAudioGetPortConfig(port,&got) || cellAudioPortStart(port)) sys_ppu_thread_exit(1);
    while (!stop) { if (queue_receive(queue,event,100000)) continue; u64 now=*(volatile u64*)(u64)got.index; float *o=(float*)(u64)(got.data+(u32)((now+2)%8)*2048); for (u32 i=0;i<256;i++) { p+=330.f/48000; if (p>=1) p-=1; o[2*i]=o[2*i+1]=(p<.5f?p*4-1:3-p*4)*.2f; } ++blocks; }
    cellAudioPortStop(port); cellAudioPortClose(port); cellAudioRemoveNotifyEventQueue(key); lv2(129,queue,1,0,0,0,0); cellAudioQuit();
    sys_ppu_thread_exit(0);
}
static void bar(u32 x,u32 y,u32 w,u32 h,u32 color) { if (!w) return; put1(0x8c0,w<<16|x); put1(0x8c4,h<<16|y); put1(0x1d90,color); put1(0x1d94,0xf0); put1(0x8c0,GW<<16); put1(0x8c4,GH<<16); }
int main(void) {
    static const char name[]="Rows"; static struct { u32 type,entry,segments,count; } image; static u32 opd[4][2]; const void *body[4]={(void*)producer,(void*)consumer,(void*)stepper,(void*)music};
    for (u32 i=0;i<4;i++) descriptor(opd[i],body[i]);
    CHECK(graphics_start() && !lv2(169,6,0,0,0,0,0) && !sys_spu_image_import(&image,crunch,1));
    u32 mutex[4]={2,16,0,0}; CHECK(!sys_lwmutex_create(lock,mutex) && !sys_lwcond_create(filled,lock,mutex+2) && !sys_lwcond_create(emptied,lock,mutex+2));
    static u32 sem_attr[8]={2,0x200}; CHECK(!lv2(90,(u64)semaphore,(u64)sem_attr,0,8,0,0) && !lv2(90,(u64)(semaphore+1),(u64)sem_attr,0,8,0,0));
    // Everything starts together
    u64 id[9],v; u32 group,spu[4];
    struct { u32 size,name,type,container; } ga={sizeof name,EA(name),0,0}; struct { u32 name,length,option; } ta={EA(name),sizeof name,0};
    job[1]=ROWS; job[2]=EA(pixels); job[3]=POINTS;
    CHECK(!lv2(170,(u64)&group,4,100,(u64)&ga,0,0)); for (u32 i=0;i<4;i++) { u64 a[4]={1,EA(job),i,0}; CHECK(!lv2(172,(u64)(spu+i),group,i,(u64)&image,(u64)&ta,(u64)a)); }
    for (u32 i=0;i<9;i++) CHECK(!sys_ppu_thread_create(id+i,opd[i<2?0:i<4?1:i<8?2:3],i<4?i&1:i-4,i==8?500:1000+(s32)(i&3),16384,1,"core"));
    CHECK(!lv2(173,group,0,0,0,0,0));
    u32 frame=0;
    for (;frame<FRAMES;frame++) {
        frame_begin(0xff0b1326);
        bar(80,100,head/2,60,0xff68e2ff); bar(80,200,generation*5,60,0xffffb454); bar(80,300,(job[0]>ROWS?ROWS:job[0])*8,60,0xff9bdc6a); bar(80,400,blocks*4>1100?1100:blocks*4,60,0xffd783ff); bar(80,500,frame*20,60,0xffe8edf7);
        show();
    }
    u32 cause,status; CHECK(!lv2(178,group,(u64)&cause,(u64)&status,0,0,0) && cause==2);
    u32 rows=0; for (u32 i=0;i<4;i++) { u32 r; CHECK(!lv2(165,spu[i],(u64)&r,0,0,0,0)); rows+=r; }
    CHECK(rows==ROWS && !lv2(171,group,0,0,0,0,0) && !sys_spu_image_close(&image));
    u32 h=2166136261u; for (u32 i=0;i<ROWS*POINTS;i++) h=(h^pixels[i])*16777619u; CHECK(h==0x2b8b4331u);
    for (u32 i=0;i<2;i++) CHECK(!lv2(44,id[i],(u64)&v,0,0,0,0));
    for (u32 i=0;i<2;i++) { sys_lwmutex_lock(lock,0); while (head-tail==8) sys_lwcond_wait(emptied,0); ring[head++&7]=0; sys_lwcond_signal_all(filled); sys_lwmutex_unlock(lock); } // one end mark each
    stop=1; for (u32 i=2;i<9;i++) CHECK(!lv2(44,id[i],(u64)&v,0,0,0,0) && !v);
    CHECK(taken[0]+taken[1]==2*ITEMS && sum[0]+sum[1]==100000u*ITEMS+ITEMS*(ITEMS+1)); // nothing lost or doubled
    CHECK(atomic_word==800 && generation==200 && !torn);
    CHECK(!lv2(91,semaphore[0],0,0,0,0,0) && !lv2(91,semaphore[1],0,0,0,0,0) && !sys_lwcond_destroy(filled) && !sys_lwcond_destroy(emptied) && !sys_lwmutex_destroy(lock) && blocks);
    _sys_printf("MULTICORE 9 PPU threads, 4 SPUs, %d frames, %d audio blocks, %d + %d items, 200 barriers",(int)frame,(int)blocks,(int)taken[0],(int)taken[1]);
    return 42;
}
