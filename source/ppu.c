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
static void invalidate(Ppu *cpu,uint64_t address) {
    if ((cpu->reservation>>7)==(address>>7)) cpu->reserved_bytes=0;
}
PpuStatus ppu_write32(Ppu *cpu, uint64_t address, uint32_t value) {
    if (!valid32(cpu, address)) return PPU_BAD_ADDRESS;
    invalidate(cpu,address);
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
// D, DS and indexed transfers share fault handling and delayed RA writeback.
static PpuStatus transfer(Ppu *c, unsigned rt, unsigned ra, uint64_t addr,
                          unsigned width, int store, int update, int sign, int fp) {
    if (update && (!ra || (!store && !fp && ra==rt))) return PPU_UNSUPPORTED;
    uint64_t bits=0;
    if (store) {
        if (!fp) bits=c->gpr[rt];
        else if (width==8) memcpy(&bits,&c->fpr[rt],8);
        else {
            float f=(float)c->fpr[rt];
            uint32_t word;
            memcpy(&word,&f,4);
            bits=word;
        }
    }
    if (!fp && width==4 && c->io && (uint32_t)addr>=0xe0000000u) {
        uint32_t word=(uint32_t)bits;
        PpuStatus rc=c->io(c,(uint32_t)addr,store,&word);
        if (rc!=PPU_OK) return rc;
        bits=word;
    } else {
        if ((addr&(width-1)) || !span(c,addr,width)) return PPU_BAD_ADDRESS;
        if (store) invalidate(c,addr);
        uint8_t *p=c->memory+addr;
        for (unsigned i=0;i<width;i++) {
            if (store) p[i]=(uint8_t)(bits>>(8*(width-1-i)));
            else bits=(bits<<8)|p[i];
        }
    }
    if (!store) {
        if (sign) {
            uint64_t high=UINT64_C(1)<<(width*8-1);
            bits=(bits^high)-high;
        }
        if (!fp) c->gpr[rt]=bits;
        else if (width==8) memcpy(&c->fpr[rt],&bits,8);
        else {
            uint32_t word=(uint32_t)bits;
            float f;
            memcpy(&f,&word,4);
            c->fpr[rt]=f;
        }
    }
    if (update) c->gpr[ra]=addr;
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
    case 4: { // VMX integer arithmetic and logical operations
        unsigned xo=insn&2047, width=0;
        int subtract=0;
        switch (xo) {
        case 0: width=1; break;
        case 64: width=2; break;
        case 128: width=4; break;
        case 1024: width=1; subtract=1; break;
        case 1088: width=2; subtract=1; break;
        case 1152: width=4; subtract=1; break;
        case 1028: case 1092: case 1156: case 1220: case 1284: break;
        default: return PPU_UNSUPPORTED;
        }
        if (width) {
            for (unsigned i=0;i<16;i+=width) {
                uint32_t a=0,b=0;
                for (unsigned j=0;j<width;j++) {
                    a=(a<<8)|cpu->vr[ra][i+j];
                    b=(b<<8)|cpu->vr[rb][i+j];
                }
                uint32_t v=subtract?a-b:a+b;
                for (unsigned j=0;j<width;j++)
                    cpu->vr[rt][i+j]=(uint8_t)(v>>(8*(width-1-j)));
            }
        } else {
            for (unsigned i=0;i<16;i++) {
                uint8_t a=cpu->vr[ra][i],b=cpu->vr[rb][i],v;
                switch (xo) {
                case 1028: v=a&b; break;
                case 1092: v=a&~b; break;
                case 1156: v=a|b; break;
                case 1220: v=a^b; break;
                default: v=~(a|b); break;
                }
                cpu->vr[rt][i]=v;
            }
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
    case 27: cpu->gpr[ra]=cpu->gpr[rt] ^ ((uint64_t)uimm<<16); break;
    case 29:
        cpu->gpr[ra]=cpu->gpr[rt]&((uint64_t)uimm<<16);
        compare(cpu,0,cpu->gpr[ra],0,1,1);
        break;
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
    case 32: case 33: // lwz[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,4,0,op&1,0,0);
        break;
    case 34: case 35: // lbz[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,1,0,op&1,0,0);
        break;
    case 36: case 37: // stw[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,4,1,op&1,0,0);
        break;
    case 38: case 39: // stb[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,1,1,op&1,0,0);
        break;
    case 40: case 41: // lhz[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,2,0,op&1,0,0);
        break;
    case 42: case 43: // lha[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,2,0,op&1,1,0);
        break;
    case 44: case 45: // sth[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,2,1,op&1,0,0);
        break;
    case 48: case 49: // lfs[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,4,0,op&1,0,1);
        break;
    case 50: case 51: // lfd[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,8,0,op&1,0,1);
        break;
    case 52: case 53: // stfs[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,4,1,op&1,0,1);
        break;
    case 54: case 55: // stfd[u]
        status=transfer(cpu,rt,ra,base+(uint64_t)(int64_t)imm,8,1,op&1,0,1);
        break;
    case 58: case 62: {
        unsigned form=insn&3;
        if (form==3 || (form==2 && op==62)) return PPU_UNSUPPORTED;
        uint64_t addr=base+(uint64_t)(int64_t)(imm-(int32_t)form);
        status=transfer(cpu,rt,ra,addr,form==2?4:8,op==62,form==1,form==2,0);
        break;
    }
    case 63: case 59: {
        unsigned xo=(insn>>1)&31, fc=(insn>>6)&31;
        if (lk) return PPU_UNSUPPORTED;
        double a=cpu->fpr[ra], b=cpu->fpr[rb], v;
        if (op==63 && xo==8) {
            if (ra) return PPU_UNSUPPORTED;
            uint64_t bits;
            memcpy(&bits,&cpu->fpr[rb],8);
            switch (insn&2047) {
            case 40<<1: bits^=UINT64_C(1)<<63; break; // fneg
            case 72<<1: break; // fmr
            case 264<<1: bits&=UINT64_MAX>>1; break; // fabs
            default: return PPU_UNSUPPORTED;
            }
            memcpy(&cpu->fpr[rt],&bits,8);
            break;
        }
        if (op==63 && !(insn&2047)) { // fcmpu
            if (rt&3) return PPU_UNSUPPORTED;
            unsigned shift=28-rt, value=a<b?8:a>b?4:a==b?2:1;
            cpu->cr=(cpu->cr&~(15u<<shift))|(value<<shift);
            break;
        }
        if (xo==25 ? rb!=0 : fc!=0) return PPU_UNSUPPORTED;
        switch (xo) {
        case 18: v=a/b; break;
        case 20: v=a-b; break;
        case 21: v=a+b; break;
        case 25: v=a*cpu->fpr[fc]; break;
        default: return PPU_UNSUPPORTED;
        }
        cpu->fpr[rt]=op==59?(double)(float)v:v;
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
        cpu->reserved_bytes=0;
        status = cpu->syscall_fn(cpu);
        if (status == PPU_STOP) ++cpu->steps;
        if (status != PPU_OK) return status;
        break;
    case 14: // addi / li
        cpu->gpr[rt] = base + (uint64_t)(int64_t)imm;
        break;
    case 15: // addis / lis
        cpu->gpr[rt] = base + (uint64_t)((int64_t)imm * 65536);
        break;
    case 24: // ori (RS=rt, RA=destination)
        cpu->gpr[ra] = cpu->gpr[rt] | uimm;
        break;
    case 18: { // b / bl, AA and LK
        if (lk) cpu->lr = next;
        next = aa ? (uint32_t)disp : cpu->pc + (uint32_t)disp;
        break;
    }
    case 31:
        switch (insn & 0x7ff) {
        case 598u<<1: case 854u<<1: // sync / eieio, execution is serialized
            if (ra || rb || (rt && (rt!=1 || (insn&2047)!=(598u<<1)))) return PPU_UNSUPPORTED;
            break;
        case 20u<<1: case 84u<<1: // lwarx / ldarx
        case (150u<<1)|1: case (214u<<1)|1: { // stwcx. / stdcx.
            uint64_t addr=base+cpu->gpr[rb];
            unsigned width=(insn&128)?8:4;
            if ((addr&(width-1)) || !span(cpu,addr,width)) return PPU_BAD_ADDRESS;
            if (!lk) {
                status=transfer(cpu,rt,ra,addr,width,0,0,0,0);
                if (status!=PPU_OK) return status;
                cpu->reservation=addr;
                cpu->reserved_bytes=width;
            } else {
                int ok=cpu->reserved_bytes==width && cpu->reservation==addr;
                cpu->reserved_bytes=0;
                if (ok) {
                    status=transfer(cpu,rt,ra,addr,width,1,0,0,0);
                    if (status!=PPU_OK) return status;
                }
                cpu->cr=(cpu->cr&0x0fffffffu)|(ok?0x20000000u:0);
            }
            break;
        }
        case 0: case 32u<<1:
            if (rt&2) return PPU_UNSUPPORTED;
            compare(cpu,rt>>2,cpu->gpr[ra],cpu->gpr[rb],rt&1,(insn&64)==0);
            break;
        case 103u<<1: case 231u<<1: {
            uint64_t a=(base+cpu->gpr[rb]) & ~UINT64_C(15);
            if (!span(cpu,a,16)) return PPU_BAD_ADDRESS;
            if ((insn&2047)==206) memcpy(cpu->vr[rt],cpu->memory+a,16);
            else { invalidate(cpu,a); memcpy(cpu->memory+a,cpu->vr[rt],16); }
            break;
        }
        case 23u<<1: case 55u<<1: // lwz[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],4,0,(insn>>6)&1,0,0);
            break;
        case 87u<<1: case 119u<<1: // lbz[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],1,0,(insn>>6)&1,0,0);
            break;
        case 151u<<1: case 183u<<1: // stw[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],4,1,(insn>>6)&1,0,0);
            break;
        case 215u<<1: case 247u<<1: // stb[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],1,1,(insn>>6)&1,0,0);
            break;
        case 279u<<1: case 311u<<1: // lhz[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],2,0,(insn>>6)&1,0,0);
            break;
        case 343u<<1: case 375u<<1: // lha[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],2,0,(insn>>6)&1,1,0);
            break;
        case 407u<<1: case 439u<<1: // sth[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],2,1,(insn>>6)&1,0,0);
            break;
        case 535u<<1: case 567u<<1: // lfs[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],4,0,(insn>>6)&1,0,1);
            break;
        case 599u<<1: case 631u<<1: // lfd[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],8,0,(insn>>6)&1,0,1);
            break;
        case 663u<<1: case 695u<<1: // stfs[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],4,1,(insn>>6)&1,0,1);
            break;
        case 727u<<1: case 759u<<1: // stfd[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],8,1,(insn>>6)&1,0,1);
            break;
        case 21u<<1: case 53u<<1: // ld[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],8,0,(insn>>6)&1,0,0);
            break;
        case 149u<<1: case 181u<<1: // std[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],8,1,(insn>>6)&1,0,0);
            break;
        case 341u<<1: case 373u<<1: // lwa[u]x
            status=transfer(cpu,rt,ra,base+cpu->gpr[rb],4,0,(insn>>6)&1,1,0);
            break;
        case 124u<<1: case (124u<<1)|1: // nor
        case 60u<<1: case (60u<<1)|1: // andc
        case 284u<<1: case (284u<<1)|1: // eqv
        case 412u<<1: case (412u<<1)|1: // orc
        case 476u<<1: case (476u<<1)|1: { // nand
            uint64_t a=cpu->gpr[rt], b=cpu->gpr[rb], v;
            switch ((insn>>1)&1023) {
            case 124: v=~(a|b); break;
            case 60: v=a&~b; break;
            case 284: v=~(a^b); break;
            case 412: v=a|~b; break;
            default: v=~(a&b); break;
            }
            cpu->gpr[ra]=v;
            if (lk) compare(cpu,0,v,0,1,1);
            break;
        }
        case 316u<<1: case (316u<<1)|1:
            cpu->gpr[ra]=cpu->gpr[rt]^cpu->gpr[rb];
            if (lk) compare(cpu,0,cpu->gpr[ra],0,1,1);
            break;
        case 28u<<1: cpu->gpr[ra]=cpu->gpr[rt]&cpu->gpr[rb]; break;
        case 40u<<1: cpu->gpr[rt]=cpu->gpr[rb]-cpu->gpr[ra]; break;
        case 233u<<1: cpu->gpr[rt]=cpu->gpr[ra]*cpu->gpr[rb]; break;
        case 235u<<1: {
            uint64_t v=(uint32_t)(cpu->gpr[ra]*cpu->gpr[rb]);
            cpu->gpr[rt]=(v^0x80000000u)-0x80000000u;
            break;
        }
        case 922u<<1: case (922u<<1)|1: // extsh
            cpu->gpr[ra]=((cpu->gpr[rt]&65535)^32768)-32768;
            if (lk) compare(cpu,0,cpu->gpr[ra],0,1,1);
            break;
        case 24u<<1: case (24u<<1)|1: // slw
        case 536u<<1: case (536u<<1)|1: // srw
        case 27u<<1: case (27u<<1)|1: // sld
        case 539u<<1: case (539u<<1)|1: { // srd
            unsigned xo=(insn>>1)&1023;
            unsigned wide=xo==27 || xo==539;
            unsigned n=(unsigned)cpu->gpr[rb]&(wide?127:63);
            uint64_t v=wide?cpu->gpr[rt]:(uint32_t)cpu->gpr[rt];
            if (n>=(wide?64:32)) v=0;
            else if (xo==24 || xo==27) v<<=n;
            else v>>=n;
            cpu->gpr[ra]=wide?v:(uint32_t)v;
            if (lk) compare(cpu,0,cpu->gpr[ra],0,1,1);
            break;
        }
        case 26u<<1: case (26u<<1)|1: // cntlzw
        case 58u<<1: case (58u<<1)|1: { // cntlzd
            unsigned width=((insn>>1)&1023)==26?32:64, n=0;
            uint64_t v=cpu->gpr[rt];
            while (n<width && !(v&(UINT64_C(1)<<(width-1-n)))) ++n;
            cpu->gpr[ra]=n;
            if (lk) compare(cpu,0,n,0,1,1);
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
        if (insn==0x4c00012cu) break; // isync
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
    if (status!=PPU_OK) return status;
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
    case PPU_DEADLOCK: return "DEADLOCK";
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
