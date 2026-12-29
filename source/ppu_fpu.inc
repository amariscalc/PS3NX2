// SPDX-License-Identifier: MIT
// Scalar floating point. Results follow IEEE 754 with PowerPC NaN selection.
// FPSCR keeps the rounding mode and software-written bits. Exception and class
// flags are not derived from results.
#define F(n) (c->fpr[n])
static inline uint64_t fbits(double d) { uint64_t v; memcpy(&v,&d,8); return v; }
static inline double fvalue(uint64_t v) { double d; memcpy(&d,&v,8); return d; }
#define QUIET UINT64_C(0x0008000000000000)
#define DEFAULT_NAN UINT64_C(0x7ff8000000000000)

// Exact single/double conversions of the architecture, including signaling NaNs.
static double widen(uint32_t w) {
    unsigned e=(w>>23)&255;
    if (e==255) return fvalue((uint64_t)(w&0x80000000u)<<32|UINT64_C(0x7ff0000000000000)|
                              (uint64_t)(w&0x7fffff)<<29);
    float f;
    memcpy(&f,&w,4);
    return f;
}
static uint32_t narrow(double d) {
    uint64_t v=fbits(d);
    unsigned e=(v>>52)&2047;
    if (e>896 || !(v<<1)) return (uint32_t)(v>>32&0xc0000000u)|(uint32_t)(v>>29&0x3fffffff);
    if (e>=874) {
        uint64_t m=(UINT64_C(1)<<52)|(v&UINT64_C(0xfffffffffffff));
        return (uint32_t)(v>>32&0x80000000u)|(uint32_t)(m>>(29+897-e));
    }
    return (uint32_t)(v>>32&0x80000000u);
}
static double nan_result(double a,double b,double m) {
    // Operand priority is FRA, FRB, FRC.
    double pick=a!=a?a:b!=b?b:m;
    return fvalue(pick!=pick?fbits(pick)|QUIET:DEFAULT_NAN);
}
static void fp_record(Ppu *c,uint32_t op) {
    if (op&1) c->cr=(c->cr&0xf0ffffffu)|(c->fpscr>>28)<<24;
}
#if defined(__aarch64__)
static uint64_t enter_mode(unsigned rn) {
    static const unsigned char mode[]={0,3,1,2}; // nearest, zero, +inf, -inf
    uint64_t old;
    __asm__ volatile("mrs %0, fpcr":"=r"(old));
    __asm__ volatile("msr fpcr, %0"::"r"((old&~UINT64_C(0xc00000))|(uint64_t)mode[rn]<<22));
    return old;
}
static void leave_mode(uint64_t old) { __asm__ volatile("msr fpcr, %0"::"r"(old)); }
#elif defined(__x86_64__)
static uint64_t enter_mode(unsigned rn) {
    static const unsigned char mode[]={0,3,2,1};
    uint32_t old=__builtin_ia32_stmxcsr();
    __builtin_ia32_ldmxcsr((old&~0x6000u)|(uint32_t)mode[rn]<<13);
    return old;
}
static void leave_mode(uint64_t old) { __builtin_ia32_ldmxcsr((uint32_t)old); }
#else
static uint64_t enter_mode(unsigned rn) { (void)rn; return 0; }
static void leave_mode(uint64_t old) { (void)old; }
#endif
static inline int is_single(double d) { return (double)(float)d==d; }

typedef enum { FADD, FSUB, FMUL, FDIV, FSQRT, FMADD, FMSUB } Arith;
static double arith(Arith kind,double a,double b,double m,int single) {
    volatile double x=a,y=b,z=m; // the active rounding mode must apply at run time
    switch (kind) {
    case FADD: return single?(float)(x+y):x+y;
    case FSUB: return single?(float)(x-y):x-y;
    case FMUL: return single?(float)(x*z):x*z;
    case FDIV: return single?(float)(x/y):x/y;
    case FSQRT: return single?(float)sqrt(y):sqrt(y);
    default: {
        double s=kind==FMSUB?-y:y;
        if (!single) return fma(x,z,s);
        // One rounding when every operand is a single, as compiled code provides.
        if (is_single(a) && is_single(b) && is_single(m)) return fmaf((float)x,(float)z,(float)s);
        return (float)fma(x,z,s);
    }
    }
}
static PpuStatus fp_arith(Ppu *c,uint32_t op,Arith kind,int negate) {
    int single=op>>26==59;
    double a=kind==FSQRT?0:F(RA),b=kind==FMUL?0:F(RB),m=kind>=FMADD || kind==FMUL?F(RC):0,v;
    if (c->fpscr&3) {
        uint64_t old=enter_mode(c->fpscr&3);
        v=arith(kind,a,b,m,single);
        leave_mode(old);
    } else v=arith(kind,a,b,m,single);
    if (v!=v) {
        v=nan_result(a,b,m);
        if (single) v=fvalue(fbits(v)&~UINT64_C(0x1fffffff));
    } else if (negate) v=-v;
    F(RT)=v;
    fp_record(c,op);
    NEXT;
}
OP(fadd) { return fp_arith(c,op,FADD,0); }
OP(fsub) { return fp_arith(c,op,FSUB,0); }
OP(fmul) { return fp_arith(c,op,FMUL,0); }
OP(fdiv) { return fp_arith(c,op,FDIV,0); }
OP(fsqrt) { return fp_arith(c,op,FSQRT,0); }
OP(fmadd) { return fp_arith(c,op,FMADD,0); }
OP(fmsub) { return fp_arith(c,op,FMSUB,0); }
OP(fnmadd) { return fp_arith(c,op,FMADD,1); }
OP(fnmsub) { return fp_arith(c,op,FMSUB,1); }
// Estimates return the correctly rounded value, which is within the
// architected tolerance but not bit-identical to the Cell lookup tables.
OP(fres) {
    double b=F(RB);
    F(RT)=b!=b?nan_result(b,b,b):(double)(float)(1.0/b); fp_record(c,op); NEXT;
}
OP(frsqrte) {
    double b=F(RB),v=b==0?copysign((double)INFINITY,b):1.0/sqrt(b);
    F(RT)=v!=v?nan_result(b,b,b):v; fp_record(c,op); NEXT;
}
OP(fsel) { F(RT)=F(RA)>=0?F(RC):F(RB); fp_record(c,op); NEXT; }
OP(fmr) { F(RT)=F(RB); fp_record(c,op); NEXT; }
OP(fneg) { F(RT)=fvalue(fbits(F(RB))^(UINT64_C(1)<<63)); fp_record(c,op); NEXT; }
OP(fabs) { F(RT)=fvalue(fbits(F(RB))&(UINT64_MAX>>1)); fp_record(c,op); NEXT; }
OP(fnabs) { F(RT)=fvalue(fbits(F(RB))|(UINT64_C(1)<<63)); fp_record(c,op); NEXT; }
static double round_mode(double b,unsigned rn) {
    if (b!=b || fabs(b)>=0x1p52) return b;
    double t=trunc(b),d=b-t;
    switch (rn) {
    case 0: return fabs(d)>.5 || (fabs(d)==.5 && fmod(t,2)!=0)?t+copysign(1,b):t;
    case 1: return t;
    case 2: return ceil(b);
    default: return floor(b);
    }
}
OP(frsp) {
    double b=F(RB);
    if (b!=b) F(RT)=fvalue((fbits(b)|QUIET)&~UINT64_C(0x1fffffff));
    else {
        uint64_t old=enter_mode(c->fpscr&3);
        volatile double x=b;
        F(RT)=(double)(float)x;
        leave_mode(old);
    }
    fp_record(c,op); NEXT;
}
static uint64_t to_int64(double b) {
    if (b!=b || b< -0x1p63) return UINT64_C(1)<<63;
    if (b>=0x1p63) return INT64_MAX;
    return (uint64_t)(int64_t)b;
}
static uint64_t to_int32(double b) {
    uint32_t v=b!=b || b< -0x1p31?0x80000000u:b>=0x1p31?0x7fffffffu:(uint32_t)(int32_t)b;
    return UINT64_C(0xfff8000000000000)|v;
}
OP(fctid) { F(RT)=fvalue(to_int64(round_mode(F(RB),c->fpscr&3))); fp_record(c,op); NEXT; }
OP(fctidz) { F(RT)=fvalue(to_int64(round_mode(F(RB),1))); fp_record(c,op); NEXT; }
OP(fctiw) { F(RT)=fvalue(to_int32(round_mode(F(RB),c->fpscr&3))); fp_record(c,op); NEXT; }
OP(fctiwz) { F(RT)=fvalue(to_int32(round_mode(F(RB),1))); fp_record(c,op); NEXT; }
OP(fcfid) {
    uint64_t old=enter_mode(c->fpscr&3);
    volatile int64_t v=(int64_t)fbits(F(RB));
    F(RT)=(double)v;
    leave_mode(old);
    fp_record(c,op); NEXT;
}
OP(fcmp) {
    double a=F(RA),b=F(RB);
    unsigned s=28-4*(RT>>2),v=a<b?8:a>b?4:a==b?2:1;
    c->cr=(c->cr&~(15u<<s))|(v<<s);
    c->fpscr=(c->fpscr&~0xf000u)|(v<<12);
    NEXT;
}
OP(mffs) { F(RT)=fvalue(UINT64_C(0xfff8000000000000)|c->fpscr); fp_record(c,op); NEXT; }
OP(mtfsf) {
    uint32_t m=0;
    for (unsigned i=0;i<8;i++) if (op&(0x20000u<<i)) m|=15u<<(4*i);
    m&=~0x60000000u; // FEX and VX are summaries
    c->fpscr=(c->fpscr&~m)|((uint32_t)fbits(F(RB))&m); fp_record(c,op); NEXT;
}
OP(mtfsfi) {
    unsigned s=28-4*(RT>>2);
    uint32_t m=(15u<<s)&~0x60000000u;
    c->fpscr=(c->fpscr&~m)|((((op>>12)&15u)<<s)&m); fp_record(c,op); NEXT;
}
OP(mtfsb0) { if (RT!=1 && RT!=2) c->fpscr&=~(0x80000000u>>RT); fp_record(c,op); NEXT; }
OP(mtfsb1) { if (RT!=1 && RT!=2) c->fpscr|=0x80000000u>>RT; fp_record(c,op); NEXT; }
OP(mcrfs) {
    unsigned from=28-4*(RA>>2),to=28-4*(RT>>2),v=(c->fpscr>>from)&15;
    c->cr=(c->cr&~(15u<<to))|(v<<to);
    c->fpscr&=~((15u<<from)&0x9ff80700u); // exception bits clear when copied
    NEXT;
}

#define FLOAD(name,ea,n,conv) OP(name) { \
    uint64_t v; PpuStatus rc=rd(c,(ea),n,&v); \
    if (rc) return rc; \
    F(RT)=(conv); NEXT; }
#define FLOADU(name,ea,n,conv) OP(name) { \
    if (!RA) return PPU_UNSUPPORTED; \
    uint64_t v,a=(ea); PpuStatus rc=rd(c,a,n,&v); \
    if (rc) return rc; \
    F(RT)=(conv); G(RA)=a; NEXT; }
FLOAD(lfs,EA_D,4,widen((uint32_t)v)) FLOADU(lfsu,EA_D,4,widen((uint32_t)v))
FLOAD(lfsx,EA_X,4,widen((uint32_t)v)) FLOADU(lfsux,EA_X,4,widen((uint32_t)v))
FLOAD(lfd,EA_D,8,fvalue(v)) FLOADU(lfdu,EA_D,8,fvalue(v))
FLOAD(lfdx,EA_X,8,fvalue(v)) FLOADU(lfdux,EA_X,8,fvalue(v))
STORES(stfs,4,narrow(F(RT))) STORES(stfd,8,fbits(F(RT)))
STORE(stfiwx,EA_X,4,fbits(F(RT)))

static PpuFn decode_fpu(uint32_t op) {
    int wide=op>>26==63;
    switch ((op>>1)&31) {
    case 18: return op_fdiv;
    case 20: return op_fsub;
    case 21: return op_fadd;
    case 22: return op_fsqrt;
    case 23: return wide?op_fsel:NULL;
    case 24: return wide?NULL:op_fres;
    case 25: return op_fmul;
    case 26: return wide?op_frsqrte:NULL;
    case 28: return op_fmsub;
    case 29: return op_fmadd;
    case 30: return op_fnmsub;
    case 31: return op_fnmadd;
    }
    if (!wide) return NULL;
    switch ((op>>1)&1023) {
    case 0: case 32: return op_fcmp;
    case 12: return op_frsp;
    case 14: return op_fctiw;
    case 15: return op_fctiwz;
    case 38: return op_mtfsb1;
    case 40: return op_fneg;
    case 64: return op_mcrfs;
    case 70: return op_mtfsb0;
    case 72: return op_fmr;
    case 134: return op_mtfsfi;
    case 136: return op_fnabs;
    case 264: return op_fabs;
    case 583: return op_mffs;
    case 711: return op_mtfsf;
    case 814: return op_fctid;
    case 815: return op_fctidz;
    case 846: return op_fcfid;
    default: return NULL;
    }
}
