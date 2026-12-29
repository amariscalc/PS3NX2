// SPDX-License-Identifier: MIT
// AArch64 encoders shared by the PPU and SPU recompilers.
typedef struct { uint32_t *p; } Emit;
static inline void w(Emit *e,uint32_t v) { *e->p++=v; }
static inline void imm(Emit *e,unsigned d,uint64_t v) {
    if ((int64_t)v<0) {
        w(e,0x92800000u|(uint32_t)(~v&65535)<<5|d);
        for (unsigned i=1;i<4;i++) if ((v>>(16*i)&65535)!=65535) w(e,0xf2800000u|i<<21|(uint32_t)(v>>(16*i)&65535)<<5|d);
    } else {
        w(e,0xd2800000u|(uint32_t)(v&65535)<<5|d);
        for (unsigned i=1;i<4;i++) if (v>>(16*i)&65535) w(e,0xf2800000u|i<<21|(uint32_t)(v>>(16*i)&65535)<<5|d);
    }
}
static inline void rrr(Emit *e,uint32_t base,unsigned d,unsigned n,unsigned m) { w(e,base|m<<16|n<<5|d); }
static inline void rr(Emit *e,uint32_t base,unsigned d,unsigned n) { w(e,base|n<<5|d); }
enum { A_ADD=0x8b000000,A_SUB=0xcb000000,A_AND=0x8a000000,A_ORR=0xaa000000,A_EOR=0xca000000,
       A_BIC=0x8a200000,A_ORN=0xaa200000,A_EON=0xca200000,A_MUL=0x9b007c00 };
// Resolves a forward or backward branch. A zero word becomes an unconditional one.
static inline void aim(uint32_t *at,const uint32_t *to) {
    int32_t d=(int32_t)(to-at);
    if ((*at>>26)==5 || !*at) *at=0x14000000u|((uint32_t)d&0x3ffffff);
    else *at|=((uint32_t)d&0x7ffff)<<5;
}
static inline uint32_t *cbz(Emit *e,unsigned r) { w(e,0x34000000u|r); return e->p-1; }
static inline uint32_t *cbnz(Emit *e,unsigned r) { w(e,0x35000000u|r); return e->p-1; }
static inline uint32_t *jump(Emit *e) { w(e,0x14000000u); return e->p-1; }
enum { C_EQ,C_NE,C_HS,C_LO,C_MI,C_PL,C_VS,C_VC,C_HI,C_LS,C_GE,C_LT,C_GT,C_LE };
static inline uint32_t *bcond(Emit *e,unsigned c) { w(e,0x54000000u|c); return e->p-1; }

// Vector three-register operations on full quadwords. Size: 0 bytes, 1 halves, 2 words, 3 doubles.
#define V3(op,size) ((op)|(uint32_t)(size)<<22)
enum { V_ADD=0x4e208400,V_SUB=0x6e208400,V_MUL=0x4e209c00,V_CMEQ=0x6e208c00,V_CMGT=0x4e203400,V_CMHI=0x6e203400,V_CMHS=0x6e203c00,
       V_USHL=0x6e204400,V_SSHL=0x4e204400,V_UABD=0x6e207400,V_URHADD=0x6e201400,V_SRHADD=0x4e201400,V_UMIN=0x6e206c00,V_UMAX=0x6e206400,
       V_SMIN=0x4e206c00,V_SMAX=0x4e206400,V_CMTST=0x4e208c00,V_UQADD=0x6e200c00,V_SQADD=0x4e200c00,V_UQSUB=0x6e202c00,V_SQSUB=0x4e202c00,
       V_AND=0x4e201c00,V_BIC=0x4e601c00,V_ORR=0x4ea01c00,V_ORN=0x4ee01c00,V_EOR=0x6e201c00,V_BSL=0x6e601c00,V_BIT=0x6ea01c00,V_BIF=0x6ee01c00,
       V_NOT=0x6e205800,V_NEG=0x6e20b800,V_ABS=0x4e20b800,V_CNT=0x4e205800,V_CLZ=0x6e204800,V_CMLT0=0x4e20a800,V_CMEQ0=0x4e209800,
       V_FADD=0x4e20d400,V_FSUB=0x4ea0d400,V_FMUL=0x6e20dc00,V_FMLA=0x4e20cc00,V_FMLS=0x4ea0cc00,V_FNEG=0x6ea0f800,V_FABS=0x4ea0f800,
       V_FCMEQ=0x4e20e400,V_FCMGE=0x6e20e400,V_FCMGT=0x6ea0e400,V_SCVTF=0x4e21d800,V_UCVTF=0x6e21d800,
       V_UADDLP=0x6e202800,V_SMULL=0x0e60c000,V_SMULL2=0x4e60c000,V_UMULL=0x2e60c000,V_UMULL2=0x6e60c000,V_TBL1=0x4e000000,V_TBL2=0x4e002000 };
static inline void vmov(Emit *e,unsigned d,unsigned n) { if (d!=n) rrr(e,V_ORR,d,n,n); }
static inline void vext(Emit *e,unsigned d,unsigned n,unsigned m,unsigned bytes) { w(e,0x6e000000u|m<<16|bytes<<11|n<<5|d); }
// Immediate shifts by 1..bits (right) or 0..bits-1 (left).
static inline void vshl(Emit *e,unsigned size,unsigned d,unsigned n,unsigned k) { w(e,0x4f005400u|((8u<<size)+k)<<16|n<<5|d); }
static inline void vushr(Emit *e,unsigned size,unsigned d,unsigned n,unsigned k) { w(e,0x6f000400u|((16u<<size)-k)<<16|n<<5|d); }
static inline void vsshr(Emit *e,unsigned size,unsigned d,unsigned n,unsigned k) { w(e,0x4f000400u|((16u<<size)-k)<<16|n<<5|d); }
static inline void vsli(Emit *e,unsigned size,unsigned d,unsigned n,unsigned k) { w(e,0x6f005400u|((8u<<size)+k)<<16|n<<5|d); }
static inline void vsri(Emit *e,unsigned size,unsigned d,unsigned n,unsigned k) { w(e,0x6f004400u|((16u<<size)-k)<<16|n<<5|d); }
static inline void vdup(Emit *e,unsigned size,unsigned d,unsigned x) { w(e,0x4e000c00u|(1u<<size)<<16|x<<5|d); }
static inline void vduplane(Emit *e,unsigned size,unsigned d,unsigned n,unsigned lane) { w(e,0x4e000400u|((2*lane+1)<<size)<<16|n<<5|d); }
static inline void vmovi8(Emit *e,unsigned d,unsigned v) { w(e,0x4f00e400u|(v>>5)<<16|(v&31)<<5|d); }
static inline void vsplat(Emit *e,unsigned d,uint32_t v) { // every word equal, through w17 when needed
    uint32_t b=v&255;
    if (v==b*0x01010101u) { vmovi8(e,d,b); return; }
    for (unsigned s=0;s<4;s++) {
        if (!(v&~(255u<<(8*s)))) { b=v>>(8*s); w(e,0x4f000400u|(b>>5)<<16|s<<13|(b&31)<<5|d); return; }
        if (!(~v&~(255u<<(8*s)))) { b=~v>>(8*s)&255; w(e,0x6f000400u|(b>>5)<<16|s<<13|(b&31)<<5|d); return; }
    }
    if (v>>16==(v&65535)) for (unsigned s=0;s<2;s++) if (!(v&65535&~(255u<<(8*s)))) { b=(v&65535)>>(8*s); w(e,0x4f008400u|(b>>5)<<16|s<<13|(b&31)<<5|d); return; }
    imm(e,17,v);
    vdup(e,2,d,17);
}
static inline void umov(Emit *e,unsigned d,unsigned n,unsigned lane) { w(e,0x0e003c00u|(8*lane+4)<<16|n<<5|d); }
static inline void vins(Emit *e,unsigned d,unsigned lane,unsigned n,unsigned from) { w(e,0x6e000400u|(8*lane+4)<<16|(4*from)<<11|n<<5|d); }
