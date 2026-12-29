// SPDX-License-Identifier: MIT
#include "rpcs3_ppu.h"
#include "Emu/Cell/SPUOpcodes.h"
#include <cstdlib>

// Single SPU diagnostic. Lane zero represents the preferred big-endian word.
namespace {
struct Local {
    u32 r[128][4];
    u32 words[65536];
};
bool run(Local& ls, unsigned budget) {
    u32 pc=0;
    while (budget--) {
        spu_opcode_t op{ls.words[pc/4]};
        pc=spu_branch_target(pc,1);
        auto &dst=ls.r[op.rt];
        const auto &src=ls.r[op.ra];
        const u32 id=spu_decode(op.opcode);
        if (!id) return op.opcode==2; // test stop code
        if ((id>>4)==0x21) {
            for (auto &v:dst) v=op.i18;
        } else if ((id>>3)==0x1c) {
            for (unsigned i=0;i<4;i++) dst[i]=src[i]+static_cast<u32>(op.si10);
        } else if (id==0xc0) {
            for (unsigned i=0;i<4;i++) dst[i]=src[i]+ls.r[op.rb][i];
        } else if ((id>>3)==0x24 || (id>>3)==0x34) {
            u32 addr=(src[0]+static_cast<u32>(op.si10)*16)&0x3fff0;
            for (unsigned i=0;i<4;i++) {
                auto &word=ls.words[addr/4+i];
                if ((id>>3)==0x24) word=dst[i];
                else dst[i]=word;
            }
        } else return false;
    }
    return false;
}
}
extern "C" int rpcs3_spu_selftest(void) {
    using namespace spu_instructions;
    auto *ls=static_cast<Local*>(std::calloc(1,sizeof(Local)));
    if (!ls) return 0;
    ls->words[0]=ILA(1,0x1000);
    ls->words[1]=ILA(2,20);
    ls->words[2]=AI(3,2,2);
    ls->words[3]=(0xc0u<<21)|(3u<<14)|(2u<<7)|4u;
    ls->words[4]=STQD(4,1,-16);
    ls->words[5]=LQD(5,1,-16);
    ls->words[6]=STOP(2);
    bool ok=!run(*ls,1) && run(*ls,7);
    for (unsigned i=0;i<4;i++)
        ok=ok && ls->r[5][i]==42 && ls->words[0xff0/4+i]==42;
    std::free(ls);
    return ok;
}
