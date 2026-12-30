// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void step(Ppu *c, uint32_t op) {
    assert(ppu_write32(c,c->pc,op)==PPU_OK);
    assert(ppu_step(c)==PPU_OK);
}
static void transfers(void) {
    static const unsigned xo[]={23,87,151,215,279,343,407,535,599,663,727,21,149,341};
    static const unsigned major[]={32,34,36,38,40,42,44,48,50,52,54,58,62,58};
    static const unsigned width[]={4,1,4,1,2,2,2,4,8,4,8,8,8,4};
    for (unsigned i=0;i<14;i++) for (unsigned form=0;form<4;form++) {
        unsigned update=form&1, indexed=form>>1, n=width[i];
        if (i==13 && form==1) continue;
        uint8_t m[512]={0};
        Ppu c;
        ppu_init(&c,m,sizeof m,0);
        c.gpr[4]=256; c.gpr[5]=8;
        int store=i==2 || i==3 || i==6 || i==9 || i==10 || i==12;
        int fp=i>=7 && i<=10;
        uint64_t bits=fp?(n==4?0x3fc00000u:UINT64_C(0x3ff8000000000000)):UINT64_MAX;
        if (store) { c.fpr[3]=1.5; c.gpr[3]=bits; }
        else for (unsigned j=0;j<n;j++) m[264+j]=(uint8_t)(bits>>(8*(n-1-j)));
        uint32_t op=(3u<<21)|(4u<<16);
        if (indexed) op|=(31u<<26)|(5u<<11)|((xo[i]+32*update)<<1);
        else if (major[i]>=58) op|=(major[i]<<26)|8|(i==13?2:update);
        else op|=((major[i]+update)<<26)|8;
        step(&c,op);
        assert(c.gpr[4]==(update?264:256));
        if (store) {
            for (unsigned j=0;j<n;j++) assert(m[264+j]==(uint8_t)(bits>>(8*(n-1-j))));
            assert(!m[263] && !m[264+n]);
        } else if (fp) assert(c.fpr[3]==1.5);
        else assert(c.gpr[3]==(i==5 || i==13 ? UINT64_MAX : UINT64_MAX>>(64-8*n)));
        c.gpr[4]=504;
        assert(ppu_write32(&c,c.pc,op)==PPU_OK);
        assert(ppu_step(&c)==PPU_BAD_ADDRESS && c.pc==4 && c.gpr[4]==504);
    }
    puts("PASS: 55 PPU transfer forms, endian, sign extension and fault writeback");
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
    transfers();
    {
        uint8_t mem[512]={0};
        Ppu a;
        ppu_init(&a,mem,sizeof mem,0);
        a.gpr[7]=256;
        a.cr=0x12345678;
        step(&a,0x7d0038a8); // ldarx
        a.gpr[8]=UINT64_C(0x8123456789abcdef);
        step(&a,0x7d0039ad); // stdcx.
        assert(a.cr==0x22345678 && mem[256]==0x81 && mem[263]==0xef);
        a.gpr[8]=0;
        step(&a,0x7d0039ad);
        assert(a.cr==0x02345678 && mem[256]==0x81);
        step(&a,0x7d003828); // lwarx
        step(&a,0x90070008); // stw into the same line: a processor's own stores do not end its reservation
        step(&a,0x7d00392d);
        assert(a.cr==0x22345678);
        step(&a,0x7d003828);
        mem[259]^=1;           // another agent changes the word
        step(&a,0x7d00392d);
        assert(a.cr==0x02345678);
        step(&a,0x7d003828);
        step(&a,0x90070080); // different line
        step(&a,0x7d00392d);
        assert(a.cr==0x22345678);
        step(&a,0x4c00012c);
        step(&a,0x7c0006ac);
        puts("PASS: PPU 32/64-bit reservations, conflicting stores, CR0 and barriers");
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
    c.fpr[1]=6; c.fpr[2]=2;
    step(&c,0xfc611024); assert(c.fpr[3]==3); // fdiv
    step(&c,0xfc61102a); assert(c.fpr[3]==8);
    step(&c,0xfc611028); assert(c.fpr[3]==4);
    step(&c,0xfc6100b2); assert(c.fpr[3]==12);
    step(&c,0xfc601850); assert(c.fpr[3]==-12);
    step(&c,0xfc801a10); assert(c.fpr[4]==12);
    step(&c,0xfc602090); assert(c.fpr[3]==12);
    step(&c,0xfc011000); assert(c.cr>>28==4);
    step(&c,0xec611024); assert(c.fpr[3]==3);
    puts("PASS: PPU integer, scalar FP and VMX byte operations");
    return 0;
}
