// SPDX-License-Identifier: MIT
#include "rpcs3_ppu.h"
#include "Emu/Cell/PPUAnalyser.h"

extern "C" Rpcs3PpuFields rpcs3_ppu_decode_fields(uint32_t instruction) {
    // RPCS3's PowerPC bitfield helpers, compiled directly from its pinned source.
    ppu_opcode_t op{instruction};
    return {
        op.main, op.rd, op.ra, op.rb, op.uimm16, op.aa, op.lk,
        op.simm16, static_cast<int32_t>(op.li) * 4
    };
}

extern "C" int rpcs3_ppu_encoding_selftest(void) {
    using namespace ppu_instructions;
    return ADDI(3, 0, 40) == 0x38600028u &&
           ADDI(3, 3, 2) == 0x38630002u &&
           STW(3, 0, 128) == 0x90600080u &&
           LWZ(4, 0, 128) == 0x80800080u &&
           BLR() == 0x4e800020u;
}

// RPCS3's original 17-bit lookup table, used to cross-check the local decoder.
extern "C" int rpcs3_ppu_known(uint32_t instruction) {
    static const ppu_decoder<ppu_itype> decoder;
    return decoder.decode(instruction)!=ppu_itype::UNK;
}
