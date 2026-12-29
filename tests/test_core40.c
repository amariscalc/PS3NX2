// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void step(Ppu *c, uint32_t op) {
    assert(ppu_write32(c,c->pc,op)==PPU_OK);
    assert(ppu_step(c)==PPU_OK);
}
int main(int argc, char **argv) {
    if (argc==2) {
        GuestReport r;
        const char *err=guest_run_file(argv[1],&r);
        if (err) { puts(err); return 1; }
        printf("%s: %s PC=%08x opcode=%08x exit=%u\n",argv[1],ppu_status(r.status),
               (unsigned)r.pc,(unsigned)r.opcode,(unsigned)r.exit_code);
        return !(r.exited && r.exit_code==73);
    }
    uint8_t m[512]={0};
    Ppu c;
    ppu_init(&c,m,sizeof m,0);
    c.gpr[3]=0x1234;
    step(&c,0xb0600100); // sth
    step(&c,0x88800101); // lbz
    step(&c,0xa0a00100); // lhz
    assert(c.gpr[4]==0x34 && c.gpr[5]==0x1234);
    step(&c,0x7c8429d6); // mullw
    assert(c.gpr[4]==0x34*0x1234);
    c.gpr[3]=UINT64_MAX;
    step(&c,0x78630020); // clrldi
    assert(c.gpr[3]==UINT32_MAX);
    ppu_write32(&c,256,0x3fc00000); // 1.5
    step(&c,0xc0200100); // lfs
    step(&c,0xec41082a); // fadds
    step(&c,0xec620072); // fmuls
    step(&c,0xd0600104); // stfs
    uint32_t word;
    assert(ppu_read32(&c,260,&word)==PPU_OK && word==0x40900000);
    memset(m+256,0x81,16);
    c.gpr[4]=256; c.gpr[5]=272;
    step(&c,0x7c2020ce); // lvx
    step(&c,0x10410800); // vaddubm
    step(&c,0x10620cc4); // vxor
    step(&c,0x7c6029ce); // stvx
    for (unsigned i=0;i<16;i++) assert(m[272+i]==0x83);
    puts("PASS: PPU integer, scalar FP and VMX byte operations");
    return 0;
}
