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
    if ((instruction & ~1u)==0x4e800420u) return RPCS3_PPU_BCLR;
    switch (decoder.decode(instruction)) {
    case ppu_itype::LWZX:
    case ppu_itype::LWZUX:
    case ppu_itype::LWARX:
    case ppu_itype::LDARX:
    case ppu_itype::STWCX:
    case ppu_itype::STDCX:
    case ppu_itype::SYNC:
    case ppu_itype::ISYNC:
    case ppu_itype::EIEIO:
    case ppu_itype::LWZU:
    case ppu_itype::LBZUX:
    case ppu_itype::LBZU:
    case ppu_itype::STWX:
    case ppu_itype::STWUX:
    case ppu_itype::STWU:
    case ppu_itype::STBUX:
    case ppu_itype::STBU:
    case ppu_itype::LHZX:
    case ppu_itype::LHZUX:
    case ppu_itype::LHZU:
    case ppu_itype::LHAX:
    case ppu_itype::LHAUX:
    case ppu_itype::LHAU:
    case ppu_itype::STHX:
    case ppu_itype::STHUX:
    case ppu_itype::STHU:
    case ppu_itype::LFSX:
    case ppu_itype::LFSUX:
    case ppu_itype::LFSU:
    case ppu_itype::LFD:
    case ppu_itype::LFDX:
    case ppu_itype::LFDUX:
    case ppu_itype::LFDU:
    case ppu_itype::STFSX:
    case ppu_itype::STFSUX:
    case ppu_itype::STFSU:
    case ppu_itype::STFD:
    case ppu_itype::STFDX:
    case ppu_itype::STFDUX:
    case ppu_itype::STFDU:
    case ppu_itype::LDX:
    case ppu_itype::LDUX:
    case ppu_itype::LDU:
    case ppu_itype::STDX:
    case ppu_itype::STDUX:
    case ppu_itype::LWA:
    case ppu_itype::LWAX:
    case ppu_itype::LWAUX:
    case ppu_itype::FDIVS:
    case ppu_itype::FDIV:
    case ppu_itype::FADD:
    case ppu_itype::FSUB:
    case ppu_itype::FMUL:
    case ppu_itype::FNEG:
    case ppu_itype::FMR:
    case ppu_itype::FABS:
    case ppu_itype::FCMPU:
        return static_cast<Rpcs3PpuKind>(instruction>>26);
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
    case ppu_itype::VADDUHM:
    case ppu_itype::VADDUWM:
    case ppu_itype::VSUBUBM:
    case ppu_itype::VSUBUHM:
    case ppu_itype::VSUBUWM:
    case ppu_itype::VAND:
    case ppu_itype::VANDC:
    case ppu_itype::VOR:
    case ppu_itype::VNOR:
    case ppu_itype::VADDUBM:
    case ppu_itype::VXOR:
        return static_cast<Rpcs3PpuKind>(4);
    case ppu_itype::CMPLI:
        return static_cast<Rpcs3PpuKind>(10);
    case ppu_itype::RLWINM:
        return static_cast<Rpcs3PpuKind>(21);
    case ppu_itype::ORIS:
        return static_cast<Rpcs3PpuKind>(25);
    case ppu_itype::XORI:
        return static_cast<Rpcs3PpuKind>(26);
    case ppu_itype::XORIS:
    case ppu_itype::ANDIS:
        return static_cast<Rpcs3PpuKind>(instruction>>26);
    case ppu_itype::ANDI:
        return static_cast<Rpcs3PpuKind>(28);
    case ppu_itype::RLDICL:
    case ppu_itype::RLDICR:
        return static_cast<Rpcs3PpuKind>(30);
    case ppu_itype::CMP:
    case ppu_itype::CMPL:
    case ppu_itype::NOR:
    case ppu_itype::ANDC:
    case ppu_itype::EQV:
    case ppu_itype::ORC:
    case ppu_itype::NAND:
    case ppu_itype::XOR:
    case ppu_itype::AND:
    case ppu_itype::SUBF:
    case ppu_itype::MULLW:
    case ppu_itype::MULLD:
    case ppu_itype::EXTSH:
    case ppu_itype::SLW:
    case ppu_itype::SRW:
    case ppu_itype::SLD:
    case ppu_itype::SRD:
    case ppu_itype::CNTLZW:
    case ppu_itype::CNTLZD:
    case ppu_itype::EXTSW:
    case ppu_itype::EXTSB:
    case ppu_itype::LBZX:
    case ppu_itype::STBX:
    case ppu_itype::LVX:
    case ppu_itype::STVX:
        return static_cast<Rpcs3PpuKind>(31);
    case ppu_itype::LBZ:
        return static_cast<Rpcs3PpuKind>(34);
    case ppu_itype::STB:
        return static_cast<Rpcs3PpuKind>(38);
    case ppu_itype::LHZ:
        return static_cast<Rpcs3PpuKind>(40);
    case ppu_itype::LHA:
        return static_cast<Rpcs3PpuKind>(42);
    case ppu_itype::STH:
        return static_cast<Rpcs3PpuKind>(44);
    case ppu_itype::LFS:
        return static_cast<Rpcs3PpuKind>(48);
    case ppu_itype::STFS:
        return static_cast<Rpcs3PpuKind>(52);
    case ppu_itype::FADDS:
    case ppu_itype::FSUBS:
    case ppu_itype::FMULS:
        return static_cast<Rpcs3PpuKind>(59);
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
