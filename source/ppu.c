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
static int span(const Ppu *c, uint64_t a, size_t n) {
    return a <= c->size && n <= c->size-a;
}
static void compare(Ppu *c, unsigned field, uint64_t a, uint64_t b, int wide, int sign) {
    if (!wide) { a=(uint32_t)a; b=(uint32_t)b; }
    uint64_t bias = sign ? UINT64_C(1) << (wide ? 63 : 31) : 0;
    unsigned shift=28-4*field;
    unsigned value=a==b ? 2 : (a^bias)<(b^bias) ? 8 : 4;
    c->cr=(c->cr & ~(15u<<shift)) | (value<<shift);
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
    case 4: { // VMX modulo byte addition and bitwise XOR
        unsigned xo = insn & 2047;
        if (xo != 0 && xo != 1220) return PPU_UNSUPPORTED;
        for (unsigned i=0;i<16;i++) {
            uint8_t a=cpu->vr[ra][i], b=cpu->vr[rb][i];
            cpu->vr[rt][i]=(uint8_t)(xo ? a^b : a+b);
        }
        break;
    }
    case 10: case 11:
        if (rt & 2) return PPU_UNSUPPORTED;
        compare(cpu,rt>>2,cpu->gpr[ra],op==10 ? uimm : (uint64_t)(int64_t)imm,rt&1,op==11);
        break;
    case 21: { // rlwinm
        unsigned mb=(insn>>6)&31, me=(insn>>1)&31;
        uint32_t v=(uint32_t)cpu->gpr[rt];
        uint32_t mask=UINT32_MAX>>mb, end=UINT32_MAX<<(31-me);
        mask=mb<=me ? mask & end : mask | end;
        cpu->gpr[ra]=((v<<rb)|(v>>((32-rb)&31))) & mask;
        if (lk) compare(cpu,0,cpu->gpr[ra],0,1,1);
        break;
    }
    case 25: cpu->gpr[ra]=cpu->gpr[rt] | ((uint64_t)uimm<<16); break;
    case 26: cpu->gpr[ra]=cpu->gpr[rt] ^ uimm; break;
    case 28:
        cpu->gpr[ra]=cpu->gpr[rt]&uimm;
        compare(cpu,0,cpu->gpr[ra],0,1,1);
        break;
    case 30: {
        unsigned xo=(insn>>2)&7, sh=rb|((insn&2)<<4);
        unsigned m=((insn>>6)&31)|(insn&32);
        if (xo>1) return PPU_UNSUPPORTED;
        uint64_t v=cpu->gpr[rt];
        cpu->gpr[ra]=((v<<sh)|(v>>((64-sh)&63))) &
                     (xo ? UINT64_MAX<<(63-m) : UINT64_MAX>>m);
        if (lk) compare(cpu,0,cpu->gpr[ra],0,1,1);
        break;
    }
    case 34: case 38: case 40: case 42: case 44: {
        uint64_t a=base+(uint64_t)(int64_t)imm;
        size_t n=op<40 ? 1 : 2;
        if (!span(cpu,a,n) || (a&(n-1))) return PPU_BAD_ADDRESS;
        uint8_t *p=cpu->memory+a;
        if (op==38) p[0]=(uint8_t)cpu->gpr[rt];
        else if (op==44) { p[0]=(uint8_t)(cpu->gpr[rt]>>8); p[1]=(uint8_t)cpu->gpr[rt]; }
        else {
            uint64_t v=n==1 ? p[0] : (p[0]<<8)|p[1];
            cpu->gpr[rt]=op==42 ? (v^0x8000)-0x8000 : v;
        }
        break;
    }
    case 48: case 52: {
        uint32_t bits;
        float f;
        uint64_t a=base+(uint64_t)(int64_t)imm;
        if (op==48) {
            if (ppu_read32(cpu,a,&bits)!=PPU_OK) return PPU_BAD_ADDRESS;
            memcpy(&f,&bits,4); cpu->fpr[rt]=f;
        } else {
            f=(float)cpu->fpr[rt]; memcpy(&bits,&f,4);
            if (ppu_write32(cpu,a,bits)!=PPU_OK) return PPU_BAD_ADDRESS;
        }
        break;
    }
    case 59: { // host rounding, no FPSCR or record forms
        unsigned xo=(insn>>1)&31, fc=(insn>>6)&31;
        if (lk || (xo==25 ? rb!=0 : fc!=0)) return PPU_UNSUPPORTED;
        double a=cpu->fpr[ra];
        if (xo==21) cpu->fpr[rt]=(float)(a+cpu->fpr[rb]);
        else if (xo==20) cpu->fpr[rt]=(float)(a-cpu->fpr[rb]);
        else if (xo==25) cpu->fpr[rt]=(float)(a*cpu->fpr[fc]);
        else return PPU_UNSUPPORTED;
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
        uint64_t a=base+(uint64_t)(int64_t)imm;
        status = cpu->io && (uint32_t)a>=0xe0000000u ?
            cpu->io(cpu,(uint32_t)a,0,&value) : ppu_read32(cpu,a,&value);
        if (status != PPU_OK) return status;
        cpu->gpr[rt] = value;
        break;
    }
    case 36: { // stw
        uint64_t a=base+(uint64_t)(int64_t)imm;
        uint32_t value=(uint32_t)cpu->gpr[rt];
        status = cpu->io && (uint32_t)a>=0xe0000000u ?
            cpu->io(cpu,(uint32_t)a,1,&value) : ppu_write32(cpu,a,value);
        if (status != PPU_OK) return status;
        break;
    }
    case 18: { // b / bl, AA and LK
        if (lk) cpu->lr = next;
        next = aa ? (uint32_t)disp : cpu->pc + (uint32_t)disp;
        break;
    }
    case 31:
        switch (insn & 0x7ff) {
        case 0: case 32u<<1:
            if (rt&2) return PPU_UNSUPPORTED;
            compare(cpu,rt>>2,cpu->gpr[ra],cpu->gpr[rb],rt&1,(insn&64)==0);
            break;
        case 103u<<1: case 231u<<1: {
            uint64_t a=(base+cpu->gpr[rb]) & ~UINT64_C(15);
            if (!span(cpu,a,16)) return PPU_BAD_ADDRESS;
            if ((insn&2047)==206) memcpy(cpu->vr[rt],cpu->memory+a,16);
            else memcpy(cpu->memory+a,cpu->vr[rt],16);
            break;
        }
        case 87u<<1: case 215u<<1: {
            uint64_t a=base+cpu->gpr[rb];
            if (!span(cpu,a,1)) return PPU_BAD_ADDRESS;
            if ((insn&2047)==174) cpu->gpr[rt]=cpu->memory[a];
            else cpu->memory[a]=(uint8_t)cpu->gpr[rt];
            break;
        }
        case 316u<<1: cpu->gpr[ra]=cpu->gpr[rt]^cpu->gpr[rb]; break;
        case 28u<<1: cpu->gpr[ra]=cpu->gpr[rt]&cpu->gpr[rb]; break;
        case 40u<<1: cpu->gpr[rt]=cpu->gpr[rb]-cpu->gpr[ra]; break;
        case 233u<<1: cpu->gpr[rt]=cpu->gpr[ra]*cpu->gpr[rb]; break;
        case 235u<<1: {
            uint64_t v=(uint32_t)(cpu->gpr[ra]*cpu->gpr[rb]);
            cpu->gpr[rt]=(v^0x80000000u)-0x80000000u;
            break;
        }
        case 954u<<1: cpu->gpr[ra]=((cpu->gpr[rt]&255)^128)-128; break;
        case 986u<<1: cpu->gpr[ra]=((cpu->gpr[rt]&UINT32_MAX)^0x80000000u)-0x80000000u; break;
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
    case 19:
        if ((insn & ~1u)==0x4e800420u) { // bctr / bctrl
            if (lk) cpu->lr=next;
            next=(uint32_t)cpu->ctr & ~3u;
            break;
        }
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
        if (cpu->tick) {
            PpuStatus pending=cpu->tick(cpu);
            if (pending!=PPU_OK) return pending;
        }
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
