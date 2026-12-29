// SPDX-License-Identifier: MIT
// Deterministic SPU differential cases shared by the host test and the RPCS3 oracle.
#pragma once
#include <stdint.h>
typedef struct { uint32_t op,a[4],b[4],t[4]; } SpuCase; // rt=1 ra=2 rb=3, rc is rt
typedef struct { const char *name; uint32_t word; uint8_t form,kind; } SpuOp;
// form: 0 RR, 1 RI7, 2 RI8, 3 RI10, 4 RI16, 5 RI18, 6 RRR (rt4=4). kind: 0 exact, 1 float, 2 fused float, 3 double, 4 fused double
#define SPU_OPS(X) \
 X(SF,0x40,0,0) X(OR,0x41,0,0) X(BG,0x42,0,0) X(SFH,0x48,0,0) X(NOR,0x49,0,0) X(ABSDB,0x53,0,0) X(ROT,0x58,0,0) X(ROTM,0x59,0,0) \
 X(ROTMA,0x5a,0,0) X(SHL,0x5b,0,0) X(ROTH,0x5c,0,0) X(ROTHM,0x5d,0,0) X(ROTMAH,0x5e,0,0) X(SHLH,0x5f,0,0) X(ROTI,0x78,1,0) X(ROTMI,0x79,1,0) \
 X(ROTMAI,0x7a,1,0) X(SHLI,0x7b,1,0) X(ROTHI,0x7c,1,0) X(ROTHMI,0x7d,1,0) X(ROTMAHI,0x7e,1,0) X(SHLHI,0x7f,1,0) X(A,0xc0,0,0) X(AND,0xc1,0,0) \
 X(CG,0xc2,0,0) X(AH,0xc8,0,0) X(NAND,0xc9,0,0) X(AVGB,0xd3,0,0) X(GB,0x1b0,0,0) X(GBH,0x1b1,0,0) X(GBB,0x1b2,0,0) X(FSM,0x1b4,0,0) \
 X(FSMH,0x1b5,0,0) X(FSMB,0x1b6,0,0) X(FREST,0x1b8,0,0) X(FRSQEST,0x1b9,0,0) X(ROTQBYBI,0x1cc,0,0) X(ROTQMBYBI,0x1cd,0,0) X(SHLQBYBI,0x1cf,0,0) \
 X(CBX,0x1d4,0,0) X(CHX,0x1d5,0,0) X(CWX,0x1d6,0,0) X(CDX,0x1d7,0,0) X(ROTQBI,0x1d8,0,0) X(ROTQMBI,0x1d9,0,0) X(SHLQBI,0x1db,0,0) X(ROTQBY,0x1dc,0,0) \
 X(ROTQMBY,0x1dd,0,0) X(SHLQBY,0x1df,0,0) X(ORX,0x1f0,0,0) X(CBD,0x1f4,1,0) X(CHD,0x1f5,1,0) X(CWD,0x1f6,1,0) X(CDD,0x1f7,1,0) X(ROTQBII,0x1f8,1,0) \
 X(ROTQMBII,0x1f9,1,0) X(SHLQBII,0x1fb,1,0) X(ROTQBYI,0x1fc,1,0) X(ROTQMBYI,0x1fd,1,0) X(SHLQBYI,0x1ff,1,0) X(CGT,0x240,0,0) X(XOR,0x241,0,0) \
 X(CGTH,0x248,0,0) X(EQV,0x249,0,0) X(CGTB,0x250,0,0) X(SUMB,0x253,0,0) X(CLZ,0x2a5,0,0) X(XSWD,0x2a6,0,0) X(XSHW,0x2ae,0,0) X(CNTB,0x2b4,0,0) \
 X(XSBH,0x2b6,0,0) X(CLGT,0x2c0,0,0) X(ANDC,0x2c1,0,0) X(CLGTH,0x2c8,0,0) X(ORC,0x2c9,0,0) X(CLGTB,0x2d0,0,0) X(CEQ,0x3c0,0,0) X(MPYHHU,0x3ce,0,0) \
 X(ADDX,0x340,0,0) X(SFX,0x341,0,0) X(CGX,0x342,0,0) X(BGX,0x343,0,0) X(MPYHHA,0x346,0,0) X(MPYHHAU,0x34e,0,0) X(MPY,0x3c4,0,0) X(MPYH,0x3c5,0,0) \
 X(MPYHH,0x3c6,0,0) X(MPYS,0x3c7,0,0) X(CEQH,0x3c8,0,0) X(MPYU,0x3cc,0,0) X(CEQB,0x3d0,0,0) X(FI,0x3d4,0,1) \
 X(FCGT,0x2c2,0,5) X(FA,0x2c4,0,1) X(FS,0x2c5,0,1) X(FM,0x2c6,0,1) X(FCMGT,0x2ca,0,5) X(FCEQ,0x3c2,0,5) X(FCMEQ,0x3ca,0,5) \
 X(DFA,0x2cc,0,3) X(DFS,0x2cd,0,3) X(DFM,0x2ce,0,3) X(DFMA,0x35c,0,4) X(DFMS,0x35d,0,4) X(DFNMS,0x35e,0,4) X(DFNMA,0x35f,0,4) X(FESD,0x3b8,0,6) X(FRDS,0x3b9,0,3) \
 X(CFLTS,0x3b0,2,1) X(CFLTU,0x3b2,2,1) X(CSFLT,0x3b4,2,1) X(CUFLT,0x3b6,2,7) X(FSMBI,0x194,4,0) X(IL,0x204,4,0) X(ILHU,0x208,4,0) X(ILH,0x20c,4,0) X(IOHL,0x304,4,0) \
 X(ORI,0x20,3,0) X(ORHI,0x28,3,0) X(ORBI,0x30,3,0) X(SFI,0x60,3,0) X(SFHI,0x68,3,0) X(ANDI,0xa0,3,0) X(ANDHI,0xa8,3,0) X(ANDBI,0xb0,3,0) X(AI,0xe0,3,0) X(AHI,0xe8,3,0) \
 X(XORI,0x220,3,0) X(XORHI,0x228,3,0) X(XORBI,0x230,3,0) X(CGTI,0x260,3,0) X(CGTHI,0x268,3,0) X(CGTBI,0x270,3,0) X(CLGTI,0x2e0,3,0) X(CLGTHI,0x2e8,3,0) X(CLGTBI,0x2f0,3,0) \
 X(MPYI,0x3a0,3,0) X(MPYUI,0x3a8,3,0) X(CEQI,0x3e0,3,0) X(CEQHI,0x3e8,3,0) X(CEQBI,0x3f0,3,0) X(ILA,0x210,5,0) \
 X(SELB,0x400,6,0) X(SHUFB,0x580,6,0) X(MPYA,0x600,6,0) X(FNMS,0x680,6,2) X(FMA,0x700,6,2) X(FMS,0x780,6,2)
enum { SPU_CASES=256 };
static const SpuOp spu_ops[]={
#define X(n,v,f,k) {#n,(uint32_t)(v)<<21,f,k},
SPU_OPS(X)
#undef X
};
enum { SPU_OP_COUNT=sizeof spu_ops/sizeof *spu_ops };
static inline uint32_t spu_random(uint64_t *s) { *s=*s*UINT64_C(6364136223846793005)+UINT64_C(1442695040888963407); return (uint32_t)(*s>>32); }
static inline uint32_t spu_value(uint64_t *s,int kind) {
    static const uint32_t edge[]={0,1,0x7fffffff,0x80000000,0xffffffff,0x8000,0x7fff,0xffff0000,0x00ff00ff,0x80808080,31,32,63,64,127};
    uint32_t r=spu_random(s),v=spu_random(s);
    if (kind) { // values whose results stay inside the ordinary single range
        if (r%16==0) return 0;
        return (v&0x807fffff)|(95+(r>>8)%64)<<23;
    }
    return r%4?v:r%8==4?edge[(r>>8)%15]:v&0xff;
}
static inline SpuCase spu_case(unsigned op,unsigned n) {
    uint64_t s=(uint64_t)(op+1)*1000003+n*7919u;
    const SpuOp *o=spu_ops+op;
    SpuCase c;
    for (unsigned i=0;i<8;i++) spu_random(&s);
    uint32_t f=spu_random(&s);
    int kind=o->kind==7?0:o->kind;
    if (o->word>>21==0x3b4) kind=0;
    for (unsigned i=0;i<4;i++) { c.a[i]=spu_value(&s,kind); c.b[i]=spu_value(&s,kind); c.t[i]=spu_value(&s,kind); }
    if (kind==3 || kind==4) for (unsigned i=0;i<4;i+=2) { // doubles in the single exponent range
        c.a[i]=(c.a[i]&0x800fffff)|(1000+c.a[i]%48)<<20; c.b[i]=(c.b[i]&0x800fffff)|(1000+c.b[i]%48)<<20; c.t[i]=(c.t[i]&0x800fffff)|(1000+c.t[i]%48)<<20;
    }
    if (kind==5) for (unsigned i=0;i<4;i++) if (spu_random(&s)&1) c.b[i]=c.a[i]^(spu_random(&s)&0x80000000u);
    if (o->form==0 && n&1 && !kind) c.b[0]=n;
    switch (o->form) {
    case 0: c.op=o->word|3u<<14|2u<<7|1; break;
    case 1: c.op=o->word|(f&127)<<14|2u<<7|1; break;
    case 2: c.op=o->word|(o->word>>21<0x3b4?173-(f%24):155-(f%32))<<14|2u<<7|1; break;
    case 3: c.op=o->word|(f&1023)<<14|2u<<7|1; break;
    case 4: c.op=o->word|(f&65535)<<7|1; break;
    case 5: c.op=o->word|(f&0x3ffff)<<7|1; break;
    default: c.op=o->word|4u<<21|3u<<14|2u<<7|1; break;
    }
    return c;
}
