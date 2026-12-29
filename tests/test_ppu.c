// SPDX-License-Identifier: MIT
#include "ppu.h"
#include "elf64.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
// Instructions the differential test cannot cover: no reference CPU has them,
// or the result is implementation defined.
static PpuStatus one(Ppu *c,uint32_t word) {
    PpuFn fn=ppu_decode(word,NULL);
    assert(fn);
    return fn(c,word);
}
static void cell_only(void) {
    uint8_t m[512],copy[512];
    Ppu c;
    for (unsigned i=0;i<512;i++) m[i]=(uint8_t)(i*7+3);
    memcpy(copy,m,512);
    for (unsigned n=0;n<16;n++) {
        ppu_init(&c,m,512,0);
        c.gpr[4]=128; c.gpr[5]=n; c.gpr[6]=n+16;
        assert(!one(&c,31u<<26|1u<<21|4u<<16|5u<<11|519u<<1));  // lvlx v1,r4,r5
        assert(!one(&c,31u<<26|2u<<21|4u<<16|6u<<11|551u<<1));  // lvrx v2,r4,r6
        assert(!one(&c,4u<<26|3u<<21|1u<<16|2u<<11|1156u));     // vor v3,v1,v2
        assert(!memcmp(c.vr[3],m+128+n,16));                    // the documented unaligned load
        memset(m+256,0,64);
        c.gpr[4]=256;
        assert(!one(&c,31u<<26|3u<<21|4u<<16|5u<<11|647u<<1));  // stvlx
        assert(!one(&c,31u<<26|3u<<21|4u<<16|6u<<11|679u<<1));  // stvrx
        assert(!memcmp(m+256+n,copy+128+n,16));
        for (unsigned i=256;i<320;i++) if (i<256+n || i>=272+n) assert(!m[i]);
        memcpy(m,copy,512);
    }
    ppu_init(&c,m,512,0);
    c.gpr[4]=200;
    assert(!one(&c,31u<<26|4u<<11|1014u<<1)); // dcbz clears one 128-byte line
    for (unsigned i=0;i<512;i++) assert(m[i]==(i>=128 && i<256?0:copy[i]));
    for (unsigned r=25;r<32;r++) c.gpr[r]=0x1122334400000000ull+r;
    c.gpr[1]=300;
    assert(!one(&c,47u<<26|25u<<21|1u<<16)); // stmw r25,0(r1)
    memset(c.gpr+25,0,7*8);
    assert(!one(&c,46u<<26|25u<<21|1u<<16)); // lmw
    for (unsigned r=25;r<32;r++) assert(c.gpr[r]==r);
    c.gpr[1]=500;
    assert(one(&c,46u<<26|25u<<21|1u<<16)==PPU_BAD_ADDRESS && c.gpr[25]==25);
    c.gpr[3]=0xe000007f;
    assert(!one(&c,0x7c6103a6) && c.so && c.ov && c.ca && c.xer_count==127); // mtxer
    assert(!one(&c,0x7c8102a6) && c.gpr[4]==0xe000007f);                      // mfxer
    assert(one(&c,0x7c7a03a6)==PPU_UNSUPPORTED);                              // mtsrr0 is privileged
    // Architected error bounds of the estimates.
    for (double x=1e-3;x<1e4;x*=1.37) {
        c.fpr[2]=x;
        assert(!one(&c,59u<<26|1u<<21|2u<<11|24u<<1) && fabs(c.fpr[1]*x-1)<1./256);
        assert(!one(&c,63u<<26|1u<<21|2u<<11|26u<<1) && fabs(c.fpr[1]*sqrt(x)-1)<1./32);
    }
}
static void branches(void) {
    uint8_t m[64]={0};
    // BO and BI forms: condition true/false, CTR zero/non-zero, always.
    static const struct { unsigned bo,ctr,bit,go,left; } t[]={
        {20,5,0,1,5},{12,5,1,1,5},{12,5,0,0,5},{4,5,0,1,5},{4,5,1,0,5},{16,2,0,1,1},{16,1,0,0,0},{18,1,0,1,0},{18,2,0,0,1},
        {8,2,1,1,1},{8,2,0,0,1},{0,2,0,1,1},{0,1,0,0,0},{10,1,1,1,0},{2,1,0,1,0},{2,1,1,0,0}};
    for (unsigned i=0;i<sizeof t/sizeof *t;i++) for (unsigned form=0;form<2;form++) {
        Ppu c;
        ppu_init(&c,m,sizeof m,0);
        c.ctr=t[i].ctr; c.cr=t[i].bit?0x20000000u:0; c.lr=32;
        assert(!ppu_write32(&c,0,form?19u<<26|t[i].bo<<21|2u<<16|33:16u<<26|t[i].bo<<21|2u<<16|33));
        assert(!ppu_step(&c) && c.pc==(t[i].go?32u:4u) && c.ctr==t[i].left && c.lr==4 && c.steps==1);
    }
}
int main(void) {
    cell_only();
    branches();
    puts("PASS: Cell vector transfers, dcbz, multiple words, XER, estimates and every branch form");
    assert(ppu_selftest());
    assert(elf64_selftest());
    uint8_t mem[128] = {0};
    Ppu c;
    uint32_t value;
    ppu_init(&c, mem, sizeof(mem), 0);
    assert(ppu_read32(&c, 1, &value) == PPU_BAD_ADDRESS);
    assert(ppu_write32(&c, 128, 1) == PPU_BAD_ADDRESS);
    assert(ppu_read32(&c, UINT64_MAX, &value) == PPU_BAD_ADDRESS);
    assert(ppu_write32(&c, 124, 0x12345678) == PPU_OK);
    assert(mem[124] == 0x12 && mem[127] == 0x78);
    assert(ppu_read32(&c, 124, &value) == PPU_OK && value == 0x12345678);
    const uint32_t code[] = {
        0x3c60ffff, // lis r3,-1
        0x6063ffff, // ori r3,r3,65535
        0x38800003, // li r4,3
        0x7ca32214, // add r5,r3,r4
        0x48000008, // b +8 skips unsupported instruction
        0,
        0x4e800020  // blr
    };
    for (size_t i=0;i<sizeof(code)/sizeof(code[0]);++i)
        assert(ppu_write32(&c, 4*i, code[i]) == PPU_OK);
    assert(ppu_run(&c, 20) == PPU_STOP);
    assert(c.gpr[3] == UINT64_MAX && c.gpr[5] == 2 && c.steps == 6);
    ppu_init(&c, mem, sizeof(mem), 0);
    assert(ppu_write32(&c, 0, 0x48000000) == PPU_OK); // branch to self
    assert(ppu_run(&c, 10) == PPU_BUDGET && c.steps == 10 && c.pc == 0);
    assert(ppu_write32(&c, 0, 0) == PPU_OK);
    assert(ppu_step(&c) == PPU_UNSUPPORTED && c.pc == 0 && c.steps == 10);
    assert(ppu_write32(&c, 0, 0x8060007f) == PPU_OK); // misaligned lwz
    assert(ppu_step(&c) == PPU_BAD_ADDRESS && c.pc == 0);
    ppu_init(&c, mem, sizeof(mem), 0);
    assert(ppu_write32(&c, 0, 0x48000009) == PPU_OK); // bl +8
    assert(ppu_write32(&c, 8, 0x4e800020) == PPU_OK);
    assert(ppu_step(&c) == PPU_OK && c.lr == 4 && c.pc == 8);
    assert(ppu_step(&c) == PPU_OK && c.pc == 4);
    // A recognized but unsupported instruction must not change architectural state.
    ppu_init(&c, mem, sizeof(mem), 0);
    c.gpr[3] = 123;
    assert(ppu_write32(&c, 0, 0x7c64026cu) == PPU_OK); // eciwx, not available to Cell guests
    assert(ppu_step(&c) == PPU_UNSUPPORTED);
    assert(c.pc == 0 && c.steps == 0 && c.gpr[3] == 123);
    assert(ppu_write32(&c, 0, 0x44000002u) == PPU_OK); // sc
    assert(ppu_step(&c) == PPU_UNSUPPORTED);
    assert(c.pc == 0 && c.steps == 0);
    puts("PASS: ELF loader, PPU synthetic program, endian, arithmetic, branch, bounds, and budget");
    return 0;
}
