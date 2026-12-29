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

extern "C" Rpcs3PpuKind rpcs3_ppu_classify(uint32_t instruction) {
    // Use the original RPCS3 17-bit instruction lookup table and instruction types.
    static const ppu_decoder<ppu_itype> decoder;
    switch (decoder.decode(instruction)) {
    case ppu_itype::MULLI: return RPCS3_PPU_MULLI;
    case ppu_itype::CMPI: return RPCS3_PPU_CMPI;
    case ppu_itype::BC: return RPCS3_PPU_BC;
    case ppu_itype::SC: return RPCS3_PPU_SC;
    case ppu_itype::LD: return RPCS3_PPU_LD;
    case ppu_itype::STD:
    case ppu_itype::STDU: return RPCS3_PPU_STD;
    case ppu_itype::MFSPR:
    case ppu_itype::MTSPR:
    case ppu_itype::OR: return RPCS3_PPU_X;
    case ppu_itype::UNK: return RPCS3_PPU_UNKNOWN;
    case ppu_itype::ADDI: return RPCS3_PPU_ADDI;
    case ppu_itype::ADDIS: return RPCS3_PPU_ADDIS;
    case ppu_itype::B: return RPCS3_PPU_B;
    case ppu_itype::BCLR: return RPCS3_PPU_BCLR;
    case ppu_itype::ORI: return RPCS3_PPU_ORI;
    case ppu_itype::ADD: return RPCS3_PPU_ADD;
    case ppu_itype::LWZ: return RPCS3_PPU_LWZ;
    case ppu_itype::STW: return RPCS3_PPU_STW;
    default: return RPCS3_PPU_NOT_IMPLEMENTED;
    }
}
