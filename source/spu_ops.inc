// SPDX-License-Identifier: MIT
// SPU instruction handlers. Halfword i is at h[i^1] and byte i at b[i^3]
// because words are stored in host order.
typedef union { uint32_t w[4]; uint16_t h[8]; uint8_t b[16]; } Quad;
#define RT (op&127)
#define RA ((op>>7)&127)
#define RB ((op>>14)&127)
#define RT4 ((op>>21)&127)
#define I7 ((op>>14)&127)
#define I8 ((op>>14)&255)
#define SI7 ((int32_t)(op<<11)>>25)
#define SI10 ((uint32_t)((int32_t)(op<<8)>>22))
#define I16 ((op>>7)&0xffff)
#define SI16 ((uint32_t)(int32_t)(int16_t)I16)
#define I18 ((op>>7)&0x3ffff)
#define SOP(name) static SpuStatus s_##name(Spu *s,uint32_t op)
#define DONE return SPU_OK
static inline Quad get(const Spu *s,unsigned r) { Quad q; memcpy(&q,s->r[r],16); return q; }
static inline void set(Spu *s,unsigned r,Quad q) { memcpy(s->r[r],&q,16); }

#define WORDS(name,expr) SOP(name) { Quad a=get(s,RA),b=get(s,RB),t=get(s,RT); (void)b; (void)t; \
    for (unsigned i=0;i<4;i++) { uint32_t x=a.w[i],y=b.w[i]; (void)y; (void)x; t.w[i]=(uint32_t)(expr); } set(s,RT,t); DONE; }
#define HALVES(name,expr) SOP(name) { Quad a=get(s,RA),b=get(s,RB),t; (void)b; \
    for (unsigned i=0;i<8;i++) { uint32_t x=a.h[i],y=b.h[i]; (void)y; (void)x; t.h[i]=(uint16_t)(expr); } set(s,RT,t); DONE; }
#define BYTES(name,expr) SOP(name) { Quad a=get(s,RA),b=get(s,RB),t; (void)b; \
    for (unsigned i=0;i<16;i++) { uint32_t x=a.b[i],y=b.b[i]; (void)y; (void)x; t.b[i]=(uint8_t)(expr); } set(s,RT,t); DONE; }
#define S16(v) ((int32_t)(int16_t)(v))
#define S8(v) ((int32_t)(int8_t)(v))
#define S32(v) ((int32_t)(v))
WORDS(a,x+y) WORDS(sf,y-x) WORDS(ai,x+SI10) WORDS(sfi,SI10-x)
WORDS(addx,x+y+(t.w[i]&1)) WORDS(sfx,y+~x+(t.w[i]&1))
WORDS(cg,((uint64_t)x+y)>>32) WORDS(bg,y>=x)
WORDS(cgx,((uint64_t)x+y+(t.w[i]&1))>>32) WORDS(bgx,((uint64_t)y+(uint32_t)~x+(t.w[i]&1))>>32)
WORDS(and,x&y) WORDS(or,x|y) WORDS(xor,x^y) WORDS(nor,~(x|y)) WORDS(nand,~(x&y)) WORDS(eqv,~(x^y))
WORDS(andc,x&~y) WORDS(orc,x|~y) WORDS(andi,x&SI10) WORDS(ori,x|SI10) WORDS(xori,x^SI10)
HALVES(ah,x+y) HALVES(sfh,y-x) HALVES(ahi,x+SI10) HALVES(sfhi,SI10-x)
HALVES(andhi,x&SI10) HALVES(orhi,x|SI10) HALVES(xorhi,x^SI10)
BYTES(andbi,x&SI10) BYTES(orbi,x|SI10) BYTES(xorbi,x^SI10)
BYTES(absdb,x>y?x-y:y-x) BYTES(avgb,(x+y+1)>>1)
WORDS(mpy,S16(x)*S16(y)) WORDS(mpyu,(x&65535)*(y&65535)) WORDS(mpyh,((x>>16)*(y&65535))<<16)
WORDS(mpys,(uint32_t)((S16(x)*S16(y))>>16)) WORDS(mpyhh,S16(x>>16)*S16(y>>16)) WORDS(mpyhhu,(x>>16)*(y>>16))
WORDS(mpyhha,t.w[i]+(uint32_t)(S16(x>>16)*S16(y>>16))) WORDS(mpyhhau,t.w[i]+(x>>16)*(y>>16))
WORDS(mpyi,S16(x)*S32(SI10)) WORDS(mpyui,(x&65535)*(SI10&65535))
WORDS(ceq,x==y?~0u:0) WORDS(cgt,S32(x)>S32(y)?~0u:0) WORDS(clgt,x>y?~0u:0)
WORDS(ceqi,x==SI10?~0u:0) WORDS(cgti,S32(x)>S32(SI10)?~0u:0) WORDS(clgti,x>SI10?~0u:0)
HALVES(ceqh,x==y?~0u:0) HALVES(cgth,S16(x)>S16(y)?~0u:0) HALVES(clgth,x>y?~0u:0)
HALVES(ceqhi,x==(SI10&65535)?~0u:0) HALVES(cgthi,S16(x)>S32(SI10)?~0u:0) HALVES(clgthi,x>(SI10&65535)?~0u:0)
BYTES(ceqb,x==y?~0u:0) BYTES(cgtb,S8(x)>S8(y)?~0u:0) BYTES(clgtb,x>y?~0u:0)
BYTES(ceqbi,x==(SI10&255)?~0u:0) BYTES(cgtbi,S8(x)>S8(SI10)?~0u:0) BYTES(clgtbi,x>(SI10&255)?~0u:0)
static inline uint32_t rol(uint32_t v,unsigned n) { n&=31; return n?v<<n|v>>(32-n):v; }
static inline uint32_t shl(uint32_t v,unsigned n) { return n&32?0:v<<(n&31); }
static inline uint32_t shr(uint32_t v,unsigned n) { return n&32?0:v>>(n&31); }
static inline uint32_t sar(uint32_t v,unsigned n) { return (uint32_t)(S32(v)>>(n&32?31:n&31)); }
WORDS(rot,rol(x,y)) WORDS(rotm,shr(x,0u-y)) WORDS(rotma,sar(x,0u-y)) WORDS(shl,shl(x,y))
WORDS(roti,rol(x,I7)) WORDS(rotmi,shr(x,0u-I7)) WORDS(rotmai,sar(x,0u-I7)) WORDS(shli,shl(x,I7))
#define ROLH(v,n) ((v)<<((n)&15)|(v)>>((16-((n)&15))&31))
#define SHLH(v,n) ((n)&16?0:(v)<<((n)&15))
#define SHRH(v,n) ((n)&16?0:(v)>>((n)&15))
#define SARH(v,n) (S16(v)>>((n)&16?15:(n)&15))
HALVES(roth,ROLH(x,y)) HALVES(rothm,SHRH(x,0u-y)) HALVES(rotmah,SARH(x,0u-y)) HALVES(shlh,SHLH(x,y))
HALVES(rothi,ROLH(x,I7)) HALVES(rothmi,SHRH(x,0u-I7)) HALVES(rotmahi,SARH(x,0u-I7)) HALVES(shlhi,SHLH(x,I7))
WORDS(clz,x?(unsigned)__builtin_clz(x):32u) WORDS(xshw,S16(x)) BYTES(cntb,__builtin_popcount(x))
HALVES(xsbh,S8(x))
SOP(xswd) { Quad a=get(s,RA),t; for (unsigned i=0;i<4;i+=2) { t.w[i]=(uint32_t)(S32(a.w[i+1])>>31); t.w[i+1]=a.w[i+1]; } set(s,RT,t); DONE; }
SOP(sumb) {
    Quad a=get(s,RA),b=get(s,RB),t;
    for (unsigned i=0;i<4;i++) {
        uint32_t x=0,y=0;
        for (unsigned j=0;j<4;j++) { x+=a.b[4*i+j]; y+=b.b[4*i+j]; }
        t.w[i]=y<<16|x;
    }
    set(s,RT,t); DONE;
}
SOP(orx) { Quad a=get(s,RA),t={{a.w[0]|a.w[1]|a.w[2]|a.w[3],0,0,0}}; set(s,RT,t); DONE; }
SOP(fsm) { uint32_t v=s->r[RA][0]; Quad t; for (unsigned i=0;i<4;i++) t.w[i]=v&(8u>>i)?~0u:0; set(s,RT,t); DONE; }
SOP(fsmh) { uint32_t v=s->r[RA][0]; Quad t; for (unsigned i=0;i<8;i++) t.h[i^1]=v&(128u>>i)?0xffff:0; set(s,RT,t); DONE; }
static void byte_mask(Spu *s,unsigned r,uint32_t v) { Quad t; for (unsigned i=0;i<16;i++) t.b[i^3]=v&(0x8000u>>i)?0xff:0; set(s,r,t); }
SOP(fsmb) { byte_mask(s,RT,s->r[RA][0]); DONE; }
SOP(fsmbi) { byte_mask(s,RT,I16); DONE; }
SOP(gb) { Quad a=get(s,RA),t={{0}}; for (unsigned i=0;i<4;i++) t.w[0]|=(a.w[i]&1)<<(3-i); set(s,RT,t); DONE; }
SOP(gbh) { Quad a=get(s,RA),t={{0}}; for (unsigned i=0;i<8;i++) t.w[0]|=(a.h[i^1]&1u)<<(7-i); set(s,RT,t); DONE; }
SOP(gbb) { Quad a=get(s,RA),t={{0}}; for (unsigned i=0;i<16;i++) t.w[0]|=(a.b[i^3]&1u)<<(15-i); set(s,RT,t); DONE; }
SOP(mpya) { Quad a=get(s,RA),b=get(s,RB),c=get(s,RT); for (unsigned i=0;i<4;i++) c.w[i]+=(uint32_t)(S16(a.w[i])*S16(b.w[i])); set(s,RT4,c); DONE; }
SOP(selb) { Quad a=get(s,RA),b=get(s,RB),c=get(s,RT); for (unsigned i=0;i<4;i++) c.w[i]=(a.w[i]&~c.w[i])|(b.w[i]&c.w[i]); set(s,RT4,c); DONE; }
SOP(shufb) {
    Quad a=get(s,RA),b=get(s,RB),c=get(s,RT),t;
    for (unsigned i=0;i<16;i++) {
        unsigned k=c.b[i];
        t.b[i]=k<128?(k&16?b.b[(k&15)^3]:a.b[(k&15)^3]):k<0xc0?0:k<0xe0?0xff:0x80;
    }
    set(s,RT4,t); DONE;
}

// Quadword shifts and rotates
__extension__ typedef unsigned __int128 Wide;
static inline Wide wide(const Spu *s,unsigned r) { const uint32_t *w=s->r[r]; return (Wide)((uint64_t)w[0]<<32|w[1])<<64|((uint64_t)w[2]<<32|w[3]); }
static inline void put_wide(Spu *s,unsigned r,Wide v) { for (unsigned i=0;i<4;i++) s->r[r][i]=(uint32_t)(v>>(96-32*i)); }
static inline Wide qshl(Wide v,unsigned n) { return n>127?0:v<<n; }
static inline Wide qshr(Wide v,unsigned n) { return n>127?0:v>>n; }
static inline Wide qrol(Wide v,unsigned n) { n&=127; return n?v<<n|v>>(128-n):v; }
#define QUADS(name,expr) SOP(name) { Wide v=wide(s,RA); uint32_t n=s->r[RB][0],k=I7; (void)n; (void)k; put_wide(s,RT,(expr)); DONE; }
QUADS(shlqbi,v<<(n&7)) QUADS(shlqbii,v<<(k&7)) QUADS(shlqby,qshl(v,8*(n&31))) QUADS(shlqbyi,qshl(v,8*(k&31))) QUADS(shlqbybi,qshl(v,8*((n>>3)&31)))
QUADS(rotqbi,qrol(v,n&7)) QUADS(rotqbii,qrol(v,k&7)) QUADS(rotqby,qrol(v,8*(n&15))) QUADS(rotqbyi,qrol(v,8*(k&15))) QUADS(rotqbybi,qrol(v,8*((n>>3)&15)))
QUADS(rotqmbi,v>>((0u-n)&7)) QUADS(rotqmbii,v>>((0u-k)&7)) QUADS(rotqmby,qshr(v,8*((0u-n)&31))) QUADS(rotqmbyi,qshr(v,8*((0u-k)&31)))
QUADS(rotqmbybi,qshr(v,8*((0u-(n>>3))&31)))
static void insertion(Spu *s,unsigned r,uint32_t at,unsigned n) {
    Quad t;
    at&=16-n;
    for (unsigned i=0;i<16;i++) t.b[i^3]=(uint8_t)(i>=at && i<at+n?(n==1?3:n==2?2:0)+i-at:16+i);
    set(s,r,t);
}
#define INSERT(name,n) SOP(name##d) { insertion(s,RT,s->r[RA][0]+I7,n); DONE; } SOP(name##x) { insertion(s,RT,s->r[RA][0]+s->r[RB][0],n); DONE; }
INSERT(cb,1) INSERT(ch,2) INSERT(cw,4) INSERT(cd,8)

SOP(il) { for (unsigned i=0;i<4;i++) s->r[RT][i]=SI16; DONE; }
SOP(ilh) { for (unsigned i=0;i<4;i++) s->r[RT][i]=I16*0x10001u; DONE; }
SOP(ilhu) { for (unsigned i=0;i<4;i++) s->r[RT][i]=I16<<16; DONE; }
SOP(ila) { for (unsigned i=0;i<4;i++) s->r[RT][i]=I18; DONE; }
SOP(iohl) { for (unsigned i=0;i<4;i++) s->r[RT][i]|=I16; DONE; }

// Local store
static inline SpuStatus load(Spu *s,unsigned r,uint32_t a) { memcpy(s->r[r],s->ls+((a&0x3fff0)>>2),16); DONE; }
static inline SpuStatus store(Spu *s,unsigned r,uint32_t a) {
    a&=0x3fff0;
    memcpy(s->ls+(a>>2),s->r[r],16);
    if (__builtin_expect(s->code[a>>SPU_GRANULE],0)) { spu_touch(s,a,16); return SPU_REDECODE; }
    DONE;
}
SOP(lqd) { return load(s,RT,s->r[RA][0]+(SI10<<4)); }
SOP(lqx) { return load(s,RT,s->r[RA][0]+s->r[RB][0]); }
SOP(lqa) { return load(s,RT,I16<<2); }
SOP(lqr) { return load(s,RT,s->pc+(I16<<2)); }
SOP(stqd) { return store(s,RT,s->r[RA][0]+(SI10<<4)); }
SOP(stqx) { return store(s,RT,s->r[RA][0]+s->r[RB][0]); }
SOP(stqa) { return store(s,RT,I16<<2); }
SOP(stqr) { return store(s,RT,s->pc+(I16<<2)); }

// Branches write pc themselves
static inline void link(Spu *s,unsigned r) { uint32_t v=(s->pc+4)&SPU_MASK; s->r[r][0]=v; s->r[r][1]=s->r[r][2]=s->r[r][3]=0; }
static inline SpuStatus branch(Spu *s,int go,uint32_t to) { s->pc=(go?to:s->pc+4)&SPU_MASK; DONE; }
static inline SpuStatus indirect(Spu *s,uint32_t op,int go,uint32_t to) {
    if (go && op&0x40000) s->interrupts=1;      // E
    else if (go && op&0x80000) s->interrupts=0; // D
    return branch(s,go,to);
}
#define REL (s->pc+(I16<<2))
SOP(br) { return branch(s,1,REL); }
SOP(bra) { return branch(s,1,I16<<2); }
SOP(brsl) { uint32_t to=REL; link(s,RT); return branch(s,1,to); }
SOP(brasl) { link(s,RT); return branch(s,1,I16<<2); }
SOP(brz) { return branch(s,!s->r[RT][0],REL); }
SOP(brnz) { return branch(s,s->r[RT][0]!=0,REL); }
SOP(brhz) { return branch(s,!(s->r[RT][0]&65535),REL); }
SOP(brhnz) { return branch(s,(s->r[RT][0]&65535)!=0,REL); }
SOP(bi) { return indirect(s,op,1,s->r[RA][0]); }
SOP(bisl) { uint32_t to=s->r[RA][0]; link(s,RT); return indirect(s,op,1,to); }
SOP(bisled) { uint32_t to=s->r[RA][0]; link(s,RT); return indirect(s,op,(spu_events(s)&s->event_mask)!=0,to); }
SOP(biz) { return indirect(s,op,!s->r[RT][0],s->r[RA][0]); }
SOP(binz) { return indirect(s,op,s->r[RT][0]!=0,s->r[RA][0]); }
SOP(bihz) { return indirect(s,op,!(s->r[RT][0]&65535),s->r[RA][0]); }
SOP(bihnz) { return indirect(s,op,(s->r[RT][0]&65535)!=0,s->r[RA][0]); }
SOP(iret) { return indirect(s,op,1,s->srr0); }
SOP(nop) { (void)s; (void)op; DONE; }
#define HALT(name,test) SOP(name) { uint32_t x=s->r[RA][0],y=s->r[RB][0]; (void)y; if (test) { s->state=SPU_HALT; return SPU_HALTED; } return branch(s,0,0); }
HALT(heq,x==y) HALT(hgt,S32(x)>S32(y)) HALT(hlgt,x>y) HALT(heqi,x==SI10) HALT(hgti,S32(x)>S32(SI10)) HALT(hlgti,x>SI10)
SOP(mfspr) { memset(s->r[RT],0,16); (void)op; DONE; }
SOP(fscrrd) { memcpy(s->r[RT],s->fpscr,16); DONE; }
SOP(fscrwr) { memcpy(s->fpscr,s->r[RA],16); DONE; }

// Single precision has no infinities, NaNs or denormals and always truncates.
// Doubles hold every product exactly. The run loop selects rounding to zero.
static inline double extended(uint32_t v) {
    unsigned e=(v>>23)&255;
    uint64_t d=(uint64_t)(v>>31)<<63;
    if (e) d|=(uint64_t)(e+896)<<52|(uint64_t)(v&0x7fffff)<<29;
    double r;
    memcpy(&r,&d,8);
    return r;
}
static inline uint32_t truncated(double v) {
    uint64_t d;
    memcpy(&d,&v,8);
    uint32_t sign=(uint32_t)(d>>32)&0x80000000u;
    int e=(int)((d>>52)&2047)-896;
    if (e<=0) return sign;
    if (e>255) return sign|0x7fffffffu;
    return sign|(uint32_t)e<<23|(uint32_t)(d>>29&0x7fffff);
}
static inline uint32_t positive(uint32_t v) { return v&0x7fffffff?v:0; } // products that vanish are +0
#define FLOATS(name,dst,expr) SOP(name) { Quad a=get(s,RA),b=get(s,RB),c=get(s,RT),t; (void)c; \
    for (unsigned i=0;i<4;i++) { double x=extended(a.w[i]),y=extended(b.w[i]),z=extended(c.w[i]); (void)z; t.w[i]=(expr); } set(s,dst,t); DONE; }
FLOATS(fa,RT,truncated(x+y)) FLOATS(fs,RT,truncated(x-y)) FLOATS(fm,RT,positive(truncated(x*y)))
FLOATS(fma,RT4,truncated(x*y+z)) FLOATS(fms,RT4,truncated(x*y-z)) FLOATS(fnms,RT4,truncated(z-x*y))
FLOATS(fceq,RT,x==y?~0u:0) FLOATS(fcgt,RT,x>y?~0u:0) FLOATS(fcmeq,RT,fabs(x)==fabs(y)?~0u:0) FLOATS(fcmgt,RT,fabs(x)>fabs(y)?~0u:0)
SOP(csflt) { Quad a=get(s,RA),t; for (unsigned i=0;i<4;i++) t.w[i]=truncated(ldexp((double)S32(a.w[i]),(int)I8-155)); set(s,RT,t); DONE; }
SOP(cuflt) { Quad a=get(s,RA),t; for (unsigned i=0;i<4;i++) t.w[i]=truncated(ldexp((double)a.w[i],(int)I8-155)); set(s,RT,t); DONE; }
SOP(cflts) {
    Quad a=get(s,RA),t;
    for (unsigned i=0;i<4;i++) {
        double v=ldexp(extended(a.w[i]),173-(int)I8);
        t.w[i]=v>=0x1p31?0x7fffffffu:v< -0x1p31?0x80000000u:(uint32_t)(int32_t)v;
    }
    set(s,RT,t); DONE;
}
SOP(cfltu) {
    Quad a=get(s,RA),t;
    for (unsigned i=0;i<4;i++) {
        double v=ldexp(extended(a.w[i]),173-(int)I8);
        t.w[i]=v>=0x1p32?~0u:v<=0?0:(uint32_t)v;
    }
    set(s,RT,t); DONE;
}
SOP(frest) {
    Quad a=get(s,RA);
    for (unsigned i=0;i<4;i++) { uint32_t v=a.w[i]; a.w[i]=spu_frest_fraction_lut[(v>>18)&31]|spu_frest_exponent_lut[(v>>23)&255]|(v&0x80000000u); }
    set(s,RT,a); DONE;
}
SOP(frsqest) {
    Quad a=get(s,RA);
    for (unsigned i=0;i<4;i++) { uint32_t v=a.w[i]; a.w[i]=spu_frsqest_fraction_lut[(v>>18)&63]|spu_frsqest_exponent_lut[(v>>23)&255]; }
    set(s,RT,a); DONE;
}
SOP(fi) { // linear interpolation between the estimate table entries
    Quad a=get(s,RA),b=get(s,RB),t;
    for (unsigned i=0;i<4;i++) {
        uint32_t v=b.w[i];
        // In units of 2^-32. The step may carry the result below one, which
        // costs one bit of the shift and one from the exponent.
        uint32_t base=(v&0x7ffc00)<<9,step=(v&0x3ff)*(a.w[i]&0x7ffff),low=step>base;
        t.w[i]=((v&0xff800000u)-(low && v&0x7f800000u?1u<<23:0))|(((base-step)>>(9-low))&0x7fffff);
    }
    set(s,RT,t); DONE;
}
// Double precision follows IEEE 754 with the rounding mode in FPSCR.
static inline double dget(const Spu *s,unsigned r,unsigned i) { uint64_t v=(uint64_t)s->r[r][2*i]<<32|s->r[r][2*i+1]; double d; memcpy(&d,&v,8); return d; }
static inline void dput(Spu *s,unsigned r,unsigned i,double d) {
    uint64_t v; memcpy(&v,&d,8);
    if (d!=d) v=UINT64_C(0x7ff8000000000000);
    s->r[r][2*i]=(uint32_t)(v>>32); s->r[r][2*i+1]=(uint32_t)v;
}
// Flips the sign of a rounded result. Written out because -fma() may become FNMADD, whose exact zero has the other sign.
static inline double opposite(double d) { uint64_t v; memcpy(&v,&d,8); v^=UINT64_C(1)<<63; memcpy(&d,&v,8); return d; }
#define DOUBLES(name,expr) SOP(name) { double t[2]; \
    for (unsigned i=0;i<2;i++) { \
        uint64_t old=platform_float_enter((s->fpscr[0]>>(i?8:10))&3,0); \
        volatile double x=dget(s,RA,i),y=dget(s,RB,i),z=dget(s,RT,i); (void)z; t[i]=(expr); platform_float_leave(old); } \
    dput(s,RT,0,t[0]); dput(s,RT,1,t[1]); DONE; }
DOUBLES(dfa,x+y) DOUBLES(dfs,x-y) DOUBLES(dfm,x*y) DOUBLES(dfma,fma(x,y,z)) DOUBLES(dfms,fma(x,y,-z)) DOUBLES(dfnms,opposite(fma(x,y,-z))) DOUBLES(dfnma,opposite(fma(x,y,z)))
SOP(fesd) {
    for (unsigned i=0;i<2;i++) {
        uint32_t v=s->r[RA][2*i];
        if (!(v&0x7f800000u)) v&=0x80000000u;
        float f; memcpy(&f,&v,4);
        dput(s,RT,i,f);
    }
    DONE;
}
SOP(frds) {
    uint32_t t[2];
    uint64_t old=platform_float_enter((s->fpscr[0]>>10)&3,0);
    for (unsigned i=0;i<2;i++) {
        volatile double d=dget(s,RA,i);
        float f=(float)d;
        memcpy(t+i,&f,4);
        if (f!=f) t[i]=0x7fc00000u;
        else if (!(t[i]&0x7f800000u)) t[i]&=0x80000000u;
    }
    platform_float_leave(old);
    s->r[RT][0]=t[0]; s->r[RT][1]=0; s->r[RT][2]=t[1]; s->r[RT][3]=0; DONE;
}
