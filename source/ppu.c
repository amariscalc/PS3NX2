// SPDX-License-Identifier: MIT
#include "ppu.h"
#include <string.h>

static int32_t sign_extend(uint32_t value, unsigned bits) {
    // All callers supply 16 or 26 bits, so signed subtraction is representable.
    const uint32_t sign = UINT32_C(1) << (bits - 1);
    return (int32_t)(value & (sign - 1)) - (int32_t)(value & sign);
}

void ppu_init(Ppu *cpu, uint8_t *memory, size_t size, uint32_t entry) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->memory = memory;
    cpu->size = size;
    cpu->pc = entry;
}
static int valid32(const Ppu *cpu, uint64_t address) {
    return cpu->memory && !(address & 3) && cpu->size >= 4 &&
           address <= (uint64_t)(cpu->size - 4) && address <= UINT32_MAX - 3;
}
PpuStatus ppu_read32(const Ppu *cpu, uint64_t address, uint32_t *value) {
    if (!value || !valid32(cpu, address)) return PPU_BAD_ADDRESS;
    const uint8_t *p = cpu->memory + (size_t)address;
    *value = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
             ((uint32_t)p[2] << 8) | p[3];
    return PPU_OK;
}
PpuStatus ppu_write32(Ppu *cpu, uint64_t address, uint32_t value) {
    if (!valid32(cpu, address)) return PPU_BAD_ADDRESS;
    uint8_t *p = cpu->memory + (size_t)address;
    p[0] = (uint8_t)(value >> 24); p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);  p[3] = (uint8_t)value;
    return PPU_OK;
}
PpuStatus ppu_step(Ppu *cpu) {
    uint32_t insn;
    PpuStatus status = ppu_read32(cpu, cpu->pc, &insn);
    if (status != PPU_OK) return status;
    const unsigned op = insn >> 26, rt = (insn >> 21) & 31,
                   ra = (insn >> 16) & 31;
    const uint64_t base = ra ? cpu->gpr[ra] : 0;
    const int32_t imm = sign_extend(insn & 0xffff, 16);
    uint32_t next = cpu->pc + 4;
    switch (op) {
    case 14: // addi / li
        cpu->gpr[rt] = base + (uint64_t)(int64_t)imm;
        break;
    case 15: // addis / lis
        cpu->gpr[rt] = base + (uint64_t)((int64_t)imm * 65536);
        break;
    case 24: // ori (RS=rt, RA=destination)
        cpu->gpr[ra] = cpu->gpr[rt] | (insn & 0xffff);
        break;
    case 32: { // lwz
        uint32_t value;
        status = ppu_read32(cpu, base + (uint64_t)(int64_t)imm, &value);
        if (status != PPU_OK) return status;
        cpu->gpr[rt] = value;
        break;
    }
    case 36: // stw
        status = ppu_write32(cpu, base + (uint64_t)(int64_t)imm, (uint32_t)cpu->gpr[rt]);
        if (status != PPU_OK) return status;
        break;
    case 18: { // b / bl, AA and LK
        const uint32_t disp = (uint32_t)sign_extend(insn & 0x03fffffc, 26);
        if (insn & 1) cpu->lr = next;
        next = (insn & 2) ? disp : cpu->pc + disp;
        break;
    }
    case 31: // add without OE/Rc (limited X-form)
        if ((insn & 0x7ff) != (266u << 1)) return PPU_UNSUPPORTED;
        cpu->gpr[rt] = cpu->gpr[ra] + cpu->gpr[(insn >> 11) & 31];
        break;
    case 19: // exact unconditional blr only
        if (insn != UINT32_C(0x4e800020)) return PPU_UNSUPPORTED;
        // A zero LR is the explicitly documented synthetic test return sentinel.
        if (cpu->lr == 0) { ++cpu->steps; return PPU_STOP; }
        next = (uint32_t)cpu->lr & ~UINT32_C(3);
        break;
    default:
        return PPU_UNSUPPORTED;
    }
    cpu->pc = next;
    ++cpu->steps;
    return PPU_OK;
}
PpuStatus ppu_run(Ppu *cpu, uint64_t budget) {
    while (budget--) {
        PpuStatus status = ppu_step(cpu);
        if (status != PPU_OK) return status;
    }
    return PPU_BUDGET;
}
const char *ppu_status(PpuStatus status) {
    switch (status) {
    case PPU_OK: return "OK";
    case PPU_STOP: return "STOP";
    case PPU_BAD_ADDRESS: return "BAD_ADDRESS";
    case PPU_UNSUPPORTED: return "UNSUPPORTED";
    case PPU_BUDGET: return "BUDGET";
    default: return "UNKNOWN";
    }
}
int ppu_selftest(void) {
    uint8_t mem[256] = {0};
    Ppu cpu;
    ppu_init(&cpu, mem, sizeof(mem), 0);
    // li r3,40; addi r3,r3,2; stw r3,128(0); lwz r4,128(0); blr
    const uint32_t code[] = {0x38600028,0x38630002,0x90600080,0x80800080,0x4e800020};
    for (size_t i = 0; i < sizeof(code)/sizeof(code[0]); ++i)
        if (ppu_write32(&cpu, i * 4, code[i]) != PPU_OK) return 0;
    return ppu_run(&cpu, 16) == PPU_STOP && cpu.gpr[3] == 42 &&
           cpu.gpr[4] == 42 && cpu.steps == 5 && mem[131] == 42;
}
