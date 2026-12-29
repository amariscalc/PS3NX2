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
int main(void) {
    uint8_t bytes[64];
    for (unsigned i=0;i<256;i++) {
        Ppu a;
        ppu_init(&a,bytes,sizeof bytes,0);
        for (unsigned j=0;j<32;j++) a.gpr[j]=((uint64_t)random_word()<<32)|j;
        const unsigned ops[]={14,15,24};
        for (unsigned j=0;j<16;j++) {
            unsigned op=ops[random_word()%3];
            assert(ppu_write32(&a,4*j,(op<<26)|(random_word()&0x3ffffff))==PPU_OK);
        }
        Ppu b=a;
        NativeBlock block={0};
        assert(native_step(&block,&a,15)==0);
        assert(native_step(&block,&a,16)==16);
        assert(ppu_run(&b,16)==PPU_BUDGET);
        assert(a.steps==b.steps && a.pc==b.pc && !memcmp(a.gpr,b.gpr,sizeof a.gpr));
        a.pc=0;
        bytes[63]^=1;
        assert(!native_step(&block,&a,16));
        release_block(&block);
    }
    puts("PASS: 4096 recompiled PPU instructions vs interpreter, budget and code changes");
}
