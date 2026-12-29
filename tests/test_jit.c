// SPDX-License-Identifier: MIT
// Block cache and native backend against single stepping. The same source runs
// on the host and, through QEMU user mode, on AArch64 where blocks are native.
#include "ppu.h"
#include "ppu_jit.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { CODE=0x10000, DATA=0x30000 };
static uint32_t rnd(void) { static uint64_t s=88172645463325252ull; s^=s<<13; s^=s>>7; s^=s<<17; return (uint32_t)(s>>16); }
static GuestMap *fresh(void) {
    GuestMap *m=guest_map_create();
    assert(m && guest_map_add(m,CODE,65536) && guest_map_add(m,DATA,131072));
    return m;
}
static void put(GuestMap *m,uint32_t a,uint32_t v) { v=__builtin_bswap32(v); memcpy(guest_map_at(m,a,4),&v,4); }
// One random instruction from the forms the compiler inlines, plus neighbours it does not.
static uint32_t pick(void) {
    unsigned t=3+rnd()%8,a=3+rnd()%8,b=3+rnd()%8,base=20+rnd()%2,index=22;
    uint32_t reg=t<<21|a<<16,im=rnd()&65535,rb=b<<11;
    static const unsigned x[]={266,233,40,235,104,28,444,316,60,412,284,124,954,922,986,24,536,27,539,794,792,26,58,476,75,11,9,73,138,10,8,136};
    static const unsigned xm[]={23,21,87,279,151,149,215,407,343,341,534,662,790,918};
    static const unsigned d[]={32,34,36,38,40,42,44,48,50,52,54};
    switch (rnd()%9) {
    case 0: { static const unsigned m[]={14,15,7,24,25,26,27,28,29,12,13,8}; return m[rnd()%12]<<26|reg|im; }
    case 1: return (10+rnd()%2)<<26|(rnd()&29)<<21|a<<16|im;
    case 2: return 31u<<26|(rnd()&29)<<21|a<<16|rb|(rnd()&1?64:0);
    case 3: { unsigned q=x[rnd()%32]; if (q==104 || q==954 || q==922 || q==986 || q==26 || q==58) rb=0; return 31u<<26|reg|rb|q<<1|(rnd()%8==0); }
    case 4: return 21u<<26|reg|(rnd()&0xffff);
    case 5: return 30u<<26|reg|(rnd()&0xffe3)|(rnd()%3)<<2;
    case 6: return d[rnd()%11]<<26|t<<21|base<<16|((rnd()%256)&65535);
    case 7: return (rnd()&1?58u:62u)<<26|t<<21|base<<16|(rnd()&0xf8);
    default: { unsigned q=xm[rnd()%14]; return 31u<<26|t<<21|base<<16|index<<11|q<<1; }
    }
}
static void same(const Ppu *a,const Ppu *b,const GuestMap *x,const GuestMap *y) {
    assert(a->pc==b->pc && a->steps==b->steps && a->cr==b->cr && a->lr==b->lr && a->ctr==b->ctr);
    assert(a->ca==b->ca && a->reserved_bytes==b->reserved_bytes);
    assert(!memcmp(a->gpr,b->gpr,sizeof a->gpr) && !memcmp(a->fpr,b->fpr,sizeof a->fpr));
    assert(!memcmp(guest_map_at(x,DATA,131072),guest_map_at(y,DATA,131072),131072));
}
static void parity(void) {
    unsigned executed=0,native=0;
    for (unsigned round=0;round<400;round++) {
        GuestMap *m=fresh(),*n=fresh();
        PpuCache *k=ppu_cache_create();
        assert(k);
        Ppu a;
        ppu_init(&a,NULL,0,CODE);
        a.map=m;
        unsigned len=8+rnd()%50;
        for (unsigned i=0;i<len;i++) { uint32_t v=pick(); put(m,CODE+4*i,v); put(n,CODE+4*i,v); }
        // Loop on CTR, alternating with a CR-dependent forward branch.
        uint32_t skip=16u<<26|(rnd()&1?12u:4u)<<21|(rnd()&31)<<16|8;
        uint32_t loop=16u<<26|16u<<21|(0x10000-4*(len+2));
        put(m,CODE+4*len,skip); put(n,CODE+4*len,skip);
        put(m,CODE+4*len+4,0x38630001); put(n,CODE+4*len+4,0x38630001);
        put(m,CODE+4*len+8,loop); put(n,CODE+4*len+8,loop);
        put(m,CODE+4*len+12,0); put(n,CODE+4*len+12,0);
        for (unsigned i=0;i<65536;i++) { uint8_t v=(uint8_t)rnd(); *guest_map_at(m,DATA+i,1)=v; *guest_map_at(n,DATA+i,1)=v; }
        for (unsigned i=0;i<32;i++) a.gpr[i]=(uint64_t)rnd()<<32|rnd();
        a.gpr[20]=DATA+64; a.gpr[21]=DATA+65536-120; a.gpr[22]=rnd()%64;
        a.ctr=40;
        Ppu b=a;
        b.map=n;
        PpuStatus x=ppu_cache_run(k,&a,1000000),y=ppu_run(&b,1000000);
        assert(x==PPU_UNSUPPORTED && y==PPU_UNSUPPORTED);
        same(&a,&b,m,n);
        executed+=(unsigned)a.steps;
        native+=ppu_cache_jit(k)->blocks;
        ppu_cache_destroy(k);
        guest_map_destroy(m);
        guest_map_destroy(n);
    }
    printf("PASS: %u instructions, cached blocks match single stepping, native blocks=%u\n",executed,native);
#ifdef __aarch64__
    assert(native);
#endif
}
static void rewriting(void) {
    // Store over the next instruction inside the running block, many times.
    GuestMap *m=fresh();
    PpuCache *k=ppu_cache_create();
    Ppu c;
    ppu_init(&c,NULL,0,CODE);
    c.map=m;
    put(m,CODE,0x90650008);     // stw r3,8(r5)
    put(m,CODE+4,0x68630003);   // xori r3,r3,3   alternates addi +1 / +2
    put(m,CODE+8,0);
    put(m,CODE+12,0x4200fff4);  // bdnz
    put(m,CODE+16,0);
    c.gpr[3]=0x38840001; c.gpr[5]=CODE; c.ctr=100;
    assert(ppu_cache_run(k,&c,1000)==PPU_UNSUPPORTED && c.pc==CODE+16);
    assert(c.gpr[4]==150 && c.steps==400 && ppu_cache_stats(k)->retired);
    // A fault inside a block reports the precise instruction.
    ppu_init(&c,NULL,0,CODE+0x1000);
    c.map=m;
    put(m,CODE+0x1000,0x38600001);
    put(m,CODE+0x1004,0x80850000);
    put(m,CODE+0x1008,0x48000000);
    c.gpr[5]=0x70000000;
    assert(ppu_cache_run(k,&c,100)==PPU_BAD_ADDRESS && c.pc==CODE+0x1004 && c.steps==1 && c.gpr[3]==1);
    ppu_cache_destroy(k);
    guest_map_destroy(m);
    puts("PASS: self-modifying stores retire blocks, faults stay precise");
}
static double seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (double)t.tv_sec+(double)t.tv_nsec/1e9; }
static void benchmark(void) {
    // Sum and store a 4096-word table.
    static const uint32_t code[]={0x38a01000,0x7ca903a6,0x7c661b78,0x80e60000,0x7c843a14,0x5484103e,0x90860000,
        0x38c60004,0x2c070000,0x4200ffe8,0x4bffffd8};
    for (unsigned mode=0;mode<2;mode++) {
        GuestMap *m=fresh();
        PpuCache *k=ppu_cache_create();
        Ppu c;
        ppu_init(&c,NULL,0,CODE);
        c.map=m; c.gpr[3]=DATA;
        for (unsigned i=0;i<11;i++) put(m,CODE+4*i,code[i]);
        double t=seconds();
        PpuStatus rc=mode?ppu_cache_run(k,&c,60000000):ppu_run(&c,20000000);
        t=seconds()-t;
        assert(rc==PPU_OK || rc==PPU_BUDGET);
        printf("BENCH %-12s %6.1f MIPS (native blocks=%u)\n",mode?"block cache":"single step",(double)c.steps/t/1e6,mode?ppu_cache_jit(k)->blocks:0);
        ppu_cache_destroy(k);
        guest_map_destroy(m);
    }
}
int main(void) {
    parity();
    rewriting();
    benchmark();
}
