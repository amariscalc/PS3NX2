// SPDX-License-Identifier: MIT
// Cross-checks the SPU core against RPCS3's instruction encoders.
#include "rpcs3_ppu.h"
#include "Emu/Cell/SPUOpcodes.h"
extern "C" {
#include "spu.h"
}
extern "C" int rpcs3_spu_selftest(void) {
    using namespace spu_instructions;
    SpuStats stats{};
    Spu *s=spu_create(nullptr,0,nullptr,&stats);
    if (!s) return 0;
    s->ls[0]=ILA(1,0x1000);
    s->ls[1]=ILA(2,20);
    s->ls[2]=AI(3,2,2);
    s->ls[3]=(0xc0u<<21)|(3u<<14)|(2u<<7)|4u;
    s->ls[4]=STQD(4,1,-16);
    s->ls[5]=LQD(5,1,-16);
    s->ls[6]=STOP(2);
    s->state=SPU_RUNNING;
    bool ok=spu_run(s,100)==SPU_OK && s->state==SPU_STOPPED && stats.steps==7;
    for (unsigned i=0;i<4;i++) ok=ok && s->r[5][i]==42 && s->ls[0xff0/4+i]==42;
    spu_destroy(s);
    return ok;
}
