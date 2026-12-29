// SPDX-License-Identifier: MIT
#include "ppu.h"
#include <string.h>
#ifdef PS3NX2_RPCS3
#include "rpcs3_ppu.h"
#else

static int32_t sign_extend(uint32_t value, unsigned bits) {
    // All callers supply 16 or 26 bits, so signed subtraction is representable.
    const uint32_t sign = UINT32_C(1) << (bits - 1);
    return (int32_t)(value & (sign - 1)) - (int32_t)(value & sign);
}

#endif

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
#ifdef PS3NX2_RPCS3
    const Rpcs3PpuFields fields = rpcs3_ppu_decode_fields(insn);
    const unsigned op = (unsigned)rpcs3_ppu_classify(insn);
    const unsigned rt = fields.rt, ra = fields.ra;
    const unsigned rb = fields.rb, uimm = fields.unsigned_imm;
    const int32_t imm = fields.signed_imm, disp = fields.branch_disp;
    const unsigned aa = fields.branch_absolute, lk = fields.branch_link;
#else
    const unsigned op = insn >> 26, rt = (insn >> 21) & 31,
                   ra = (insn >> 16) & 31, rb = (insn >> 11) & 31;
    const unsigned uimm = insn & 0xffff, aa = (insn >> 1) & 1, lk = insn & 1;
    const int32_t imm = sign_extend(uimm, 16);
    const int32_t disp = sign_extend(insn & 0x03fffffc, 26);
#endif
    const uint64_t base = ra ? cpu->gpr[ra] : 0;
    uint32_t next = cpu->pc + 4;
    switch (op) {
    case 7: // mulli
        cpu->gpr[rt] = cpu->gpr[ra] * (uint64_t)(int64_t)imm;
        break;
    case 11: { // cmpwi / cmpdi, guest XER.SO stays zero in this subset
        if (rt & 2) return PPU_UNSUPPORTED;
        unsigned shift = 28 - 4 * (rt >> 2);
        uint64_t a = cpu->gpr[ra], b = (uint64_t)(int64_t)imm;
        if (!(rt & 1)) { a = (uint32_t)a; b = (uint32_t)b; }
        uint64_t sign = UINT64_C(1) << ((rt & 1) ? 63 : 31);
        uint32_t field = a == b ? 2 : (a ^ sign) < (b ^ sign) ? 8 : 4;
        cpu->cr = (cpu->cr & ~(15u << shift)) | (field << shift);
        break;
    }
    case 16: { // bc, including bdnz and beq/bne
        if (!(rt & 4)) --cpu->ctr;
        int ctr_ok = (rt & 4) || ((cpu->ctr != 0) != !!(rt & 2));
        int cr_ok = (rt & 16) || (((cpu->cr >> (31-ra)) & 1) == !!(rt & 8));
        if (lk) cpu->lr = next;
        if (ctr_ok && cr_ok) next = (aa ? 0 : cpu->pc) + ((uint32_t)imm & ~3u);
        break;
    }
    case 17:
        if (insn != 0x44000002u || !cpu->syscall_fn) return PPU_UNSUPPORTED;
        status = cpu->syscall_fn(cpu);
        if (status == PPU_STOP) ++cpu->steps;
        if (status != PPU_OK) return status;
        break;
    case 58: // ld
    case 62: { // std / stdu
        unsigned form = insn & 3;
        if (form && !(form == 1 && op == 62 && ra)) return PPU_UNSUPPORTED;
        uint64_t addr = base + (uint64_t)(int64_t)(imm - (int32_t)form);
        if ((addr & 7) || !valid32(cpu, addr) || !valid32(cpu, addr+4))
            return PPU_BAD_ADDRESS;
        if (op == 58) {
            uint32_t hi=0, lo=0;
            ppu_read32(cpu,addr,&hi);
            ppu_read32(cpu,addr+4,&lo);
            cpu->gpr[rt] = ((uint64_t)hi << 32) | lo;
        } else {
            ppu_write32(cpu,addr,(uint32_t)(cpu->gpr[rt] >> 32));
            ppu_write32(cpu,addr+4,(uint32_t)cpu->gpr[rt]);
            if (form) cpu->gpr[ra] = addr;
        }
        break;
    }
    case 14: // addi / li
        cpu->gpr[rt] = base + (uint64_t)(int64_t)imm;
        break;
    case 15: // addis / lis
        cpu->gpr[rt] = base + (uint64_t)((int64_t)imm * 65536);
        break;
    case 24: // ori (RS=rt, RA=destination)
        cpu->gpr[ra] = cpu->gpr[rt] | uimm;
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
        if (lk) cpu->lr = next;
        next = aa ? (uint32_t)disp : cpu->pc + (uint32_t)disp;
        break;
    }
    case 31:
        switch (insn & 0x7ff) {
        case 266u << 1: cpu->gpr[rt] = cpu->gpr[ra] + cpu->gpr[rb]; break;
        case 444u << 1: cpu->gpr[ra] = cpu->gpr[rt] | cpu->gpr[rb]; break;
        case 339u << 1:
        case 467u << 1: {
            if (rb || (ra != 8 && ra != 9)) return PPU_UNSUPPORTED;
            uint64_t *spr = ra == 8 ? &cpu->lr : &cpu->ctr;
            if ((insn & 0x7ff) == (339u << 1)) cpu->gpr[rt] = *spr;
            else *spr = cpu->gpr[rt];
            break;
        }
        default: return PPU_UNSUPPORTED;
        }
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
