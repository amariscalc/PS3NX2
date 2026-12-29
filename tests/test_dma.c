#include "guest.h"
#include "raw_spu.h"
#include <assert.h>
#include <stdio.h>
static void reject_dma(uint32_t addr, uint32_t length) {
    SpuStats stats={0};
    uint8_t ram[32]={0};
    Spu *s=raw_create(ram,sizeof ram,&stats);
    assert(s);
    uint32_t code[]={0x42000001u|(addr<<7), (0x10du<<21)|(18u<<7)|1,
                     0x42000001u|(length<<7), (0x10du<<21)|(19u<<7)|1,
                     0x42001001u, (0x10du<<21)|(21u<<7)|1};
    for (unsigned i=0;i<6;i++) assert(!raw_word(s,i*4,1,&code[i]));
    uint32_t run=1;
    assert(!raw_word(s,0x4401c,1,&run));
    assert(raw_tick(s,16)==SPU_INVALID && !stats.put_bytes);
    for (unsigned i=0;i<sizeof ram;i++) assert(ram[i]==0);
    spu_destroy(s);
}
int main(int argc,char **argv) {
    reject_dma(32,16);
    reject_dma(1,16);
    reject_dma(0,16384+16);
    GuestReport r;
    assert(argc==5 && !guest_run_file(argv[1],&r));
    assert(r.exited && r.exit_code==42 && r.spu.steps==34);
    assert(!guest_run_file(argv[3],&r));
    assert(r.exited && r.exit_code==42 && r.spu.steps==58);
    SpuStats s=r.spu;
    fprintf(stderr,"PPU %s exit=%u pc=%08x SPU pc=%08x op=%08x steps=%llu GET=%u PUT=%u mail=%u/%u\n",
            ppu_status(r.status),r.exit_code,r.pc,s.pc,s.opcode,(unsigned long long)s.steps,s.get_bytes,s.put_bytes,s.received,s.sent);
    assert(r.exited && r.exit_code==42 && s.get_bytes==16 && s.put_bytes==16);
    assert(s.received==1 && s.sent==1 && s.opcode==2);
    assert(!guest_run_file(argv[4],&r));
    assert(r.exited && r.exit_code==42 && r.spu.steps==230);
    assert(r.spu.get_bytes==80 && r.spu.put_bytes==80 && r.spu.sent==5);
    puts("PASS: five SPUs, vector kernel, linked branches and indirect returns");
    assert(!guest_run_file(argv[2],&r));
    assert(r.exited && r.exit_code==42 && r.spu.steps==170);
    assert(r.spu.get_bytes==80 && r.spu.put_bytes==80);
    assert(r.spu.received==5 && r.spu.sent==5);
    puts("PASS: five independent RawSPUs, 170 steps, 80 bytes each way");
    uint8_t ram[32]={0};
    Spu *raw=raw_create(ram,sizeof ram,&s);
    assert(raw);
    uint32_t v=1;
    assert(raw_word(raw,0x44004,0,&v)==SPU_INVALID);
    assert(raw_word(raw,0x3ffff,1,&v)==SPU_INVALID);
    for(int i=0;i<4;i++) assert(!raw_word(raw,0x4400c,1,&v));
    assert(raw_word(raw,0x4400c,1,&v)==SPU_INVALID);
    assert(!raw_word(raw,0x44014,0,&v) && !v);
    spu_destroy(raw);
    puts("PASS: PPU/SPU DMA and mailbox round trip");
}
