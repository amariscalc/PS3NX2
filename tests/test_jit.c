// SPDX-License-Identifier: MIT
#include "ppu.h"
#include <assert.h>
#include <stdio.h>
#include "../source/ppu_jit.inc"

static uint32_t random_word(void) {
    static uint32_t state=42;
    state=1664525u*state+1013904223u;
    return state;
}
static void portable_parity(void) {
    NativeCache cache={0};
    uint8_t bytes[128]={0},ref[128];
    Ppu a,b;
    for (unsigned op=32;op<=45;op++) {
        ppu_init(&a,bytes,sizeof bytes,0);
        a.gpr[3]=0x81234567;
        a.gpr[4]=68;
        a.reserved_bytes=4;
        assert(!ppu_write32(&a,0,(op<<26)|(3u<<21)|(4u<<16)|0xfffc));
        assert(!ppu_write32(&a,64,0xdeadbeef));
        a.reserved_bytes=4;
        b=a;
        memcpy(ref,bytes,sizeof ref);
        b.memory=ref;
        assert(portable_step(&cache,&a,1)==1 && ppu_step(&b)==PPU_OK);
        assert(a.pc==b.pc && a.steps==b.steps && a.reserved_bytes==b.reserved_bytes);
        assert(!memcmp(a.gpr,b.gpr,sizeof a.gpr) && !memcmp(ref,bytes,sizeof ref));
    }
    ppu_init(&a,bytes,sizeof bytes,0);
    // Store replaces the next instruction, followed by a backwards link branch.
    a.gpr[3]=0x38840001;
    assert(!ppu_write32(&a,0,0x90600004));
    assert(!ppu_write32(&a,4,0x38840002));
    assert(!ppu_write32(&a,8,0x4bfffffd));
    assert(portable_step(&cache,&a,7)==7 && a.gpr[4]==3 && a.lr==12 && a.pc==4);
    assert(cache.hits && cache.branches==3 && cache.transfers==15);
    assert(!ppu_write32(&a,4,0x80600081));
    assert(!portable_step(&cache,&a,1) && a.pc==4 && a.steps==7);
    assert(ppu_step(&a)==PPU_BAD_ADDRESS);
    release_cache(&cache);
    puts("PASS: portable PPU transfers, writeback, code changes, branches and faults");
}
int main(void) {
    portable_parity();
    uint8_t bytes[64];
    for (unsigned i=0;i<256;i++) {
        Ppu a;
        ppu_init(&a,bytes,sizeof bytes,0);
        for (unsigned j=0;j<32;j++) a.gpr[j]=((uint64_t)random_word()<<32)|j;
        const unsigned ops[]={14,15,24,25,26,7,27};
        const unsigned xo[]={266,40,233,444,316,28};
        for (unsigned j=0;j<16;j++) {
            const unsigned n=sizeof ops/sizeof *ops;
            unsigned pick=(i*16+j)%(n+sizeof xo/sizeof *xo);
            uint32_t word=random_word();
            word=pick<n?(ops[pick]<<26)|(word&0x3ffffff):
                 (31u<<26)|(word&0x3fff800)|(xo[pick-n]<<1);
            assert(ppu_write32(&a,4*j,word)==PPU_OK);
        }
        Ppu b=a;
        NativeCache block={0};
        assert(native_step(&block,&a,15)==0);
        assert(native_step(&block,&a,16)==16);
        assert(ppu_run(&b,16)==PPU_BUDGET);
        assert(a.steps==b.steps && a.pc==b.pc && !memcmp(a.gpr,b.gpr,sizeof a.gpr));
#ifdef PS3NX2_SIMULATE_JIT_FAILURE
        assert(block.failure && block.decoded_steps==16 && !block.blocks[0].run);
#else
        assert(!block.failure && !block.decoded_steps);
#endif
        a.pc=0;
        bytes[63]^=1;
        assert(!native_step(&block,&a,16));
        release_cache(&block);
    }
    uint8_t code[33*512]={0};
    Ppu c;
    ppu_init(&c,code,sizeof code,0);
    NativeCache cache={0};
    for (unsigned i=0;i<33;i++) {
        c.pc=i*512;
        for (unsigned j=0;j<4;j++) assert(!ppu_write32(&c,c.pc+4*j,0x38630001));
        assert(native_step(&cache,&c,16)==(i==32?0u:4u));
    }
    assert(cache.used==32 && c.gpr[3]==128);
    c.pc=0;
    assert(native_step(&cache,&c,16)==4 && c.gpr[3]==132);
    release_cache(&cache);
    puts("PASS: native cache collisions, saturation and reuse");
    puts("PASS: 4096 recompiled PPU instructions vs interpreter, budget and code changes");
}
