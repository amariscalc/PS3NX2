// SPDX-License-Identifier: MIT
// Random programs over the whole PPU decode table: integer, CR, XER, scalar
// float, VMX and memory forms. Native code must equal single stepping.
#include "ppu_jit.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { CODE=0x10000, DATA=0x30000 };
static uint64_t seed=88172645463325252ull;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>7; seed^=seed<<17; return (uint32_t)(seed>>16); }
static void put(GuestMap *m,uint32_t a,uint32_t v) { v=__builtin_bswap32(v); memcpy(guest_map_at(m,a,4),&v,4); }
static uint32_t pick(unsigned round) {
    static const uint16_t memory[]={23,55,21,53,87,119,279,311,343,375,341,373,151,183,149,181,215,247,407,439,535,567,599,631,663,695,727,759,534,790,532,662,918,660,
        103,359,7,39,71,231,487,135,167,199,519,551,647,679,6,38,20,84,150,214,983};
    for (;;) {
        unsigned t=3+rnd()%10,a=3+rnd()%10,b=3+rnd()%10;
        uint32_t w=rnd(),regs=t<<21|a<<16|b<<11;
        switch (rnd()%12) {
        case 0: case 1: w=4u<<26|regs|(3+(w>>8)%10)<<6|(w&63); if ((w&63)<32) w=4u<<26|regs|(rnd()&0x7ff); break;
        case 2: w=4u<<26|regs|(rnd()&1?6u|(rnd()&31)<<6:10u|(rnd()&31)<<6); break;
        case 3: case 4: w=(rnd()&1?59u:63u)<<26|regs|(3+(w>>8)%10)<<6|(18+(w&15)%14)<<1; break;
        case 5: { static const uint16_t x[]={0,12,14,15,32,40,72,136,264,814,815,846,583,711,134,38,70,64}; w=63u<<26|regs|(uint32_t)x[w%(round%4?12:18)]<<1; break; }
        case 6: { uint32_t xo=memory[w%(sizeof memory/sizeof *memory)]; w=31u<<26|t<<21|(20+rnd()%2)<<16|22u<<11|xo<<1|(xo==150 || xo==214); break; }
        case 7: { static const uint8_t m[]={32,34,36,38,40,42,44,48,50,52,54,33,35,37,41,45,49,53,55}; w=(uint32_t)m[w%19]<<26|t<<21|(20+rnd()%2)<<16|(rnd()&0xfc); break; }
        case 8: w=(rnd()&1?58u:62u)<<26|t<<21|(20+rnd()%2)<<16|(rnd()&0xf9); break;
        case 9: w=19u<<26|(w&0x03fff800)|(uint32_t)((uint16_t[]){0,33,129,193,225,257,289,417,449}[rnd()%9])<<1; break;
        case 10: { static const uint8_t m[]={7,8,10,11,12,13,14,15,20,21,23,24,25,26,27,28,29,30}; w=(uint32_t)m[w%18]<<26|t<<21|a<<16|(rnd()&65535); if (w>>26==30 && (w&31)>19) continue; break; }
        default: {
            uint32_t xo=rnd()&1023; int skip=0;
            for (unsigned i=0;i<sizeof memory/sizeof *memory;i++) skip|=memory[i]==xo;
            // cache line, string, trap and time forms need their own operands
            if (skip || xo==4 || xo==68 || xo==371 || xo==1014 || xo==533 || xo==597 || xo==661 || xo==725) continue;
            if (xo==339 || xo==467) regs=t<<21|((uint32_t[]){1u<<16,8u<<16,9u<<16,8u<<11})[rnd()%4];
            if (xo==467 && (regs>>16&31)==9) continue; // CTR drives the loop
            w=31u<<26|regs|xo<<1|(rnd()%4==0); break;
        }
        }
        int control;
        if (ppu_decode(w,&control) && !control) return w;
    }
}
static uint64_t real(void) {
    uint32_t k=rnd()%16;
    uint64_t v=(uint64_t)rnd()<<32|rnd();
    if (k<8) { float f=(float)(int32_t)rnd()/65536.f; double d=f; memcpy(&v,&d,8); }
    else if (k<12) v=(v&~(UINT64_C(0x7ff)<<52))|(uint64_t)(900+rnd()%240)<<52;
    return v;
}
static int differs(const Ppu *a,const Ppu *b) {
    return a->pc!=b->pc || a->steps!=b->steps || a->cr!=b->cr || a->lr!=b->lr || a->ctr!=b->ctr || a->so!=b->so || a->ov!=b->ov || a->ca!=b->ca ||
        a->xer_count!=b->xer_count || a->fpscr!=b->fpscr || a->vsat!=b->vsat || a->vnj!=b->vnj || a->vrsave!=b->vrsave || a->reserved_bytes!=b->reserved_bytes ||
        memcmp(a->gpr,b->gpr,sizeof a->gpr) || memcmp(a->fpr,b->fpr,sizeof a->fpr) || memcmp(a->vr,b->vr,sizeof a->vr);
}
int main(int argc,char **argv) {
    unsigned rounds=argc>1?(unsigned)atoi(argv[1]):4000,inlined=0,called=0;
    uint64_t steps=0,native=0,built=0;
    for (unsigned round=0;round<rounds;round++) {
        uint64_t start=seed;
        GuestMap *m=guest_map_create(),*n=guest_map_create();
        PpuCache *k=ppu_cache_create();
        // Three in four programs run in short slices, which builds regions around the hot addresses.
        int regions=round%4!=0;
        ppu_cache_heat(k,regions?1:0);
        assert(m && n && k && guest_map_add(m,CODE,65536) && guest_map_add(n,CODE,65536) && guest_map_add(m,DATA,131072) && guest_map_add(n,DATA,131072));
        static uint32_t code[160];
        unsigned len=0,want=6+rnd()%70;
        while (len<want) {
            if (rnd()%12==0 && len+3<want) { // compare and a forward branch
                uint32_t field=rnd()&28;
                code[len++]=rnd()%3?(10+rnd()%2)<<26|(rnd()&29)<<21|(3+rnd()%10)<<16|(rnd()&0xffff):63u<<26|field<<21|(3+rnd()%10)<<16|(3+rnd()%10)<<11;
                code[len++]=16u<<26|(rnd()&1?12u:4u)<<21|(rnd()&1?field|(rnd()&3):rnd()&31)<<16|8;
            }
            else if (rnd()%16==0 && len+5<want) { // a local call
                code[len++]=18u<<26|9; code[len++]=18u<<26|12;
                code[len++]=pick(round); code[len++]=0x4e800020;
            } else if (rnd()%8==0 && len+20<want) { // accesses around one address through several registers
                static const uint16_t near[]={103,359,231,487,103,231,87,23,151,535};
                static const uint8_t plain[]={32,36,40,48,50,52,54,34,58,62};
                unsigned root=20+rnd()%2,k=3+rnd()%14;
                code[len++]=14u<<26|15u<<21|root<<16|(rnd()&0x7f);
                code[len++]=14u<<26|16u<<21|(uint32_t)((uint16_t[]){16,32,0xfff0,5,0x100,0x8000})[rnd()%6];
                code[len++]=14u<<26|17u<<21|(rnd()&1?15u:root)<<16|(0xfff0+rnd()%64)%65536;
                while (k--) {
                    unsigned base=((uint8_t[]){15,17,(uint8_t)root})[rnd()%3],v=3+rnd()%10,m=plain[rnd()%10];
                    switch (rnd()%8) {
                    case 0: code[len++]=14u<<26|(rnd()&1?15u:17u)<<21|(rnd()&1?15u:17u)<<16|(rnd()&0x3f); break;
                    case 1: code[len++]=pick(round); break;
                    case 2: case 3: case 4: { uint32_t xo=near[rnd()%10]; code[len++]=31u<<26|v<<21|(xo>99 && rnd()&1?0:16u)<<16|base<<11|xo<<1; if (rnd()&1 && xo>99) code[len-1]=31u<<26|v<<21|base<<16|16u<<11|xo<<1; break; }
                    default: code[len++]=m<<26|(rnd()%6?v:15u)<<21|base<<16|(rnd()&0x7c)|(m>=58?0:rnd()&3);
                    }
                }
            } else if (rnd()%16==0 && len+8<want) { // an inner loop
                unsigned top=len+1,body=1+rnd()%5;
                code[len++]=14u<<26|14u<<21|(1+rnd()%4);
                while (body--) code[len++]=pick(round);
                switch (rnd()%3) {
                case 0: code[len++]=13u<<26|14u<<21|14u<<16|65535; code[len]=16u<<26|4u<<21|2u<<16|(((top-len)*4)&0xfffc); ++len; break;
                case 1: code[len++]=14u<<26|14u<<21|14u<<16|65535; code[len++]=11u<<26|28u<<21|14u<<16; code[len]=16u<<26|12u<<21|29u<<16|(((top-len)*4)&0xfffc); ++len; break;
                default: code[len++]=14u<<26|14u<<21|14u<<16|65535; code[len++]=10u<<26|14u<<16; code[len++]=pick(round)&~1u; code[len]=16u<<26|4u<<21|2u<<16|(((top-len)*4)&0xfffc); ++len; break;
                }
            }
            code[len++]=pick(round);
        }
        code[len]=16u<<26|16u<<21|(0x10000-4*len); ++len;
        code[len++]=0;
        for (unsigned i=0;i<len;i++) { put(m,CODE+4*i,code[i]); put(n,CODE+4*i,code[i]); }
        for (unsigned i=0;i<131072;i+=8) { uint64_t v=rnd()%4?(uint64_t)rnd()<<32|rnd():real(); memcpy(guest_map_at(m,DATA+i,8),&v,8); memcpy(guest_map_at(n,DATA+i,8),&v,8); }
        Ppu a;
        ppu_init(&a,NULL,0,CODE);
        a.map=m;
        for (unsigned i=0;i<32;i++) { a.gpr[i]=rnd()%4?(uint64_t)rnd()<<32|rnd():rnd()%70; uint64_t v=real(); memcpy(a.fpr+i,&v,8);
            for (unsigned j=0;j<4;j++) { uint32_t x=rnd(); if (rnd()%3) { float f=(float)(int32_t)x/1024.f; memcpy(&x,&f,4); x=__builtin_bswap32(x); } memcpy(a.vr[i]+4*j,&x,4); } }
        a.gpr[20]=DATA+4096; a.gpr[21]=DATA+65536-300; a.gpr[22]=(rnd()%64)*(rnd()&1?1:8);
        a.ctr=25; a.vnj=round&1; a.fpscr=round%5==0?rnd()&3:0; a.cr=rnd();
        Ppu b=a;
        b.map=n;
        PpuStatus x=PPU_OK,y=ppu_run(&b,200000);
        while (x==PPU_OK && a.steps<200000) { uint64_t slice=regions?128+rnd()%200:200000; x=ppu_cache_run(k,&a,slice<200000-a.steps?slice:200000-a.steps); }
        // Cut short inside a loop: CR fields that are written before the next read may be stale.
        // The same holds where an access faults.
        if (y==PPU_BUDGET || (y==PPU_BAD_ADDRESS && regions)) { if (x==PPU_OK) x=y; a.cr=b.cr; }
        if (x!=y || differs(&a,&b) || memcmp(guest_map_at(m,DATA,131072),guest_map_at(n,DATA,131072),131072)) {
            printf("round %u seed %016llx: %s/%s pc %x/%x steps %llu/%llu cr %08x/%08x fpscr %08x/%08x ca %u/%u vsat %u/%u\n",round,(unsigned long long)start,ppu_status(x),ppu_status(y),
                a.pc,b.pc,(unsigned long long)a.steps,(unsigned long long)b.steps,a.cr,b.cr,a.fpscr,b.fpscr,a.ca,b.ca,a.vsat,b.vsat);
            for (unsigned i=0;i<32;i++) {
                if (a.gpr[i]!=b.gpr[i]) printf("r%u %016llx/%016llx\n",i,(unsigned long long)a.gpr[i],(unsigned long long)b.gpr[i]);
                if (memcmp(a.fpr+i,b.fpr+i,8)) printf("f%u %016llx/%016llx\n",i,*(unsigned long long*)(a.fpr+i),*(unsigned long long*)(b.fpr+i));
                if (memcmp(a.vr[i],b.vr[i],16)) { printf("v%u ",i); for (unsigned j=0;j<16;j++) printf("%02x",a.vr[i][j]); printf("/"); for (unsigned j=0;j<16;j++) printf("%02x",b.vr[i][j]); puts(""); }
            }
            // Narrow down to the shortest failing prefix.
            for (unsigned i=0;i<len;i++) printf("%08x ",code[i]);
            puts("");
            return 1;
        }
        steps+=a.steps; native+=ppu_cache_stats(k)->native;
        built+=ppu_cache_jit(k)->regions; inlined+=ppu_cache_jit(k)->inlined; called+=ppu_cache_jit(k)->called;
        ppu_cache_destroy(k); guest_map_destroy(m); guest_map_destroy(n);
    }
    printf("PASS: %u random PPU programs, %llu instructions agree in blocks and %llu regions (%u inlined, %u called, %.1f%% translated at run time)\n",rounds,(unsigned long long)steps,(unsigned long long)built,inlined,called,100.0*(double)native/(double)steps);
}
