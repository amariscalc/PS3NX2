// SPDX-License-Identifier: MIT
// MEMORYPRESSURE: containers, shared blocks that move between addresses, budgets, exhaustion and thousands of
// allocations, while an SPU group copies through memory that comes and goes. Nothing may leak.
#include "guest.h"
extern const u8 crunch[]; extern s32 sys_spu_image_import(void *,const void *,u32),sys_spu_image_close(void *);
extern void *_sys_malloc(u32); extern void _sys_free(void *);
typedef struct { u32 total,free; } Info;
static u32 left(void) { Info i; return lv2(352,(u64)&i,0,0,0,0,0)?0:i.free; }
static void fill(u32 at,u32 n,u32 v) { for (u32 i=0;i<n;i+=4096) *(volatile u32*)(u64)(at+i)=v+i; }
static int holds(u32 at,u32 n,u32 v) { for (u32 i=0;i<n;i+=4096) if (*(volatile u32*)(u64)(at+i)!=v+i) return 0; return 1; }
static u8 heap_code[32] ALIGN(16);
int main(void) {
    static struct { u32 type,entry,segments,count; } image; static const char name[]="Pressure"; u32 before=left(),peak=0;
    CHECK(before>100u<<20 && !lv2(169,6,0,0,0,0,0) && !sys_spu_image_import(&image,crunch,1));
    u32 cost=before-left(); // the image itself
    u32 area; CHECK(!lv2(330,0x10000000,0x200,0x10000000,(u64)&area,0,0) && !(area&0xfffffff));
    u32 programs=0,moves=0,blocks=0;
    for (u32 round=0;round<60;round++) {
        // A container with its own budget
        u32 box,at[8]; Info info; CHECK(!lv2(324,(u64)&box,16u<<20,0,0,0,0) && !lv2(343,(u64)&info,box,0,0,0,0) && info.total==16u<<20 && info.free==info.total);
        for (u32 i=0;i<4;i++) { CHECK(!lv2(350,4u<<20,box,0x400,(u64)(at+i),0,0)); fill(at[i],4u<<20,round*7+i); ++blocks; }
        CHECK((u32)lv2(350,1u<<20,box,0x400,(u64)(at+4),0,0)==0x80010004u && (u32)lv2(325,box,0,0,0,0,0)==0x8001000au);
        CHECK(!lv2(343,(u64)&info,box,0,0,0,0) && !info.free);
        // A shared block keeps its contents when it moves
        u32 id; CHECK(!lv2(332,0x8006010000000000ull|round,1u<<20,0x200,(u64)&id,0,0));
        for (u32 k=0;k<4;k++) { u32 to=area+(k*37+round)%200*0x100000; CHECK(!lv2(334,to,id,0x40000,0,0,0)); if (k) CHECK(holds(to,1u<<20,round+k-1)); fill(to,1u<<20,round+k); CHECK((u32)lv2(329,id,0,0,0,0,0)==0x8001000au); u32 same; CHECK(!lv2(335,to,(u64)&same,0,0,0,0) && same==id); ++moves; }
        { // two addresses for the same memory
            u32 a=area+0xc800000,b=area+0xd000000,out; CHECK(!lv2(334,a,id,0x40000,0,0,0) && !lv2(334,b,id,0x40000,0,0,0)); *(volatile u32*)(u64)(a+0x1234c)=round^0x5a5a; CHECK(*(volatile u32*)(u64)(b+0x1234c)==(round^0x5a5a) && holds(b,65536,round+3));
            CHECK((u32)lv2(331,area,0,0,0,0,0)==0x8001000au && !lv2(335,a,(u64)&out,0,0,0,0) && (u32)lv2(329,id,0,0,0,0,0)==0x8001000au && !lv2(335,b,(u64)&out,0,0,0,0));
        }
        CHECK(!lv2(329,id,0,0,0,0,0));
        // SPUs copy inside of the first block, which has existed for a moment
        u32 group,spu[3],source=at[0],n=round%3+1; fill(source,65536,round); struct { u32 size,name,type,container; } ga={sizeof name,EA(name),0,0}; struct { u32 name,length,option; } ta={EA(name),sizeof name,0};
        for (u32 i=0;i<4096;i++) ((u32*)(u64)source)[i]=i*round;
        CHECK(!lv2(170,(u64)&group,n,100,(u64)&ga,0,0)); for (u32 i=0;i<n;i++) { u64 a[4]={2,source,i,at[1]+i*65536}; CHECK(!lv2(172,(u64)(spu+i),group,i,(u64)&image,(u64)&ta,(u64)a)); }
        u32 cause,status; CHECK(!lv2(173,group,0,0,0,0,0) && !lv2(178,group,(u64)&cause,(u64)&status,0,0,0) && cause==2 && !lv2(171,group,0,0,0,0,0)); programs+=n;
        for (u32 i=0;i<n;i++) for (u32 k=0;k<4096;k+=5) CHECK(((u32*)(u64)(at[1]+i*65536))[k]==k*round);
        // Code that is written, run and replaced
        for (u32 i=0;i<3;i++) { u32 *p=(u32*)heap_code; p[0]=0x38600000|(round*3+i); p[1]=0x4e800020; __asm__ volatile("dcbst 0,%0\n sync\n icbi 0,%0\n isync"::"r"(p):"memory"); register u64 r3 __asm__("r3"); __asm__ volatile("mtctr %1\n bctrl":"=r"(r3):"r"(p):"ctr","lr","memory"); CHECK(r3==round*3+i); }
        void *many[64]; for (u32 i=0;i<64;i++) { many[i]=_sys_malloc(100+i*97); CHECK(many[i]); *(u32*)many[i]=i; } for (u32 i=0;i<64;i++) { CHECK(*(u32*)many[i*29%64]==i*29%64); _sys_free(many[i*29%64]); }
        u32 used=before-left(); if (used>peak) peak=used;
        CHECK(holds(at[2],4u<<20,round*7+2) && holds(at[3],4u<<20,round*7+3));
        for (u32 i=0;i<4;i++) CHECK(!lv2(349,at[i],0,0,0,0,0));
        CHECK(!lv2(325,box,0,0,0,0,0));
    }
    CHECK(!lv2(331,area,0,0,0,0,0) && !sys_spu_image_close(&image));
    u32 lost=before-left(); if (lost>cost+(2u<<20)) { _sys_printf("%d KiB missing\n",(int)(lost>>10)); return 3; } // the heap may keep what it grew by
    _sys_printf("MEMORYPRESSURE 60 rounds: %d blocks, %d moves, %d SPU programs, peak %d MiB, %d KiB kept",(int)blocks,(int)moves,(int)programs,(int)(peak>>20),(int)(lost>>10));
    return 42;
}
