// SPDX-License-Identifier: MIT
// AltiVec plus the Cell unaligned vector transfers. Registers hold big-endian
// bytes, lanes are converted to host order inside each handler.
typedef struct { uint8_t v[16]; } V8;
typedef struct { uint16_t v[8]; } V16;
typedef struct { uint32_t v[4]; } V32;
typedef struct { float v[4]; } VF;
static inline V8 vb(const Ppu *c,unsigned r) { V8 x; memcpy(&x,c->vr[r],16); return x; }
static inline V16 vh(const Ppu *c,unsigned r) {
    V16 x; memcpy(&x,c->vr[r],16);
    for (unsigned i=0;i<8;i++) x.v[i]=__builtin_bswap16(x.v[i]);
    return x;
}
static inline V32 vw(const Ppu *c,unsigned r) {
    V32 x; memcpy(&x,c->vr[r],16);
    for (unsigned i=0;i<4;i++) x.v[i]=swap32(x.v[i]);
    return x;
}
static inline void pb(Ppu *c,unsigned r,V8 x) { memcpy(c->vr[r],&x,16); }
static inline void ph(Ppu *c,unsigned r,V16 x) {
    for (unsigned i=0;i<8;i++) x.v[i]=__builtin_bswap16(x.v[i]);
    memcpy(c->vr[r],&x,16);
}
static inline void pw(Ppu *c,unsigned r,V32 x) {
    for (unsigned i=0;i<4;i++) x.v[i]=swap32(x.v[i]);
    memcpy(c->vr[r],&x,16);
}
// Non-Java mode treats denormals as zero on input and output.
static inline uint32_t flush(const Ppu *c,uint32_t v) {
    return c->vnj && !(v&0x7f800000u)?v&0x80000000u:v;
}
static inline float asf(uint32_t v) { float f; memcpy(&f,&v,4); return f; }
static inline uint32_t asu(float f) { uint32_t v; memcpy(&v,&f,4); return v; }
static VF vf(const Ppu *c,unsigned r) {
    V32 x=vw(c,r);
    VF f;
    for (unsigned i=0;i<4;i++) f.v[i]=asf(flush(c,x.v[i]));
    return f;
}
static uint32_t lane(const Ppu *c,float r,float a,float b,float d) {
    if (r!=r) {
        float p=a!=a?a:b!=b?b:d;
        return p!=p?asu(p)|0x400000u:0x7fc00000u;
    }
    return flush(c,asu(r));
}
static int32_t clamp(Ppu *c,int64_t v,int64_t lo,int64_t hi) {
    if (v<lo) { c->vsat=1; return (int32_t)lo; }
    if (v>hi) { c->vsat=1; return (int32_t)hi; }
    return (int32_t)v;
}
static uint32_t clampu(Ppu *c,int64_t v,int64_t hi) {
    if (v<0) { c->vsat=1; return 0; }
    if (v>hi) { c->vsat=1; return (uint32_t)hi; }
    return (uint32_t)v;
}

#define VB(name,expr) OP(name) { V8 a=vb(c,RA),b=vb(c,RB),d; \
    for (unsigned i=0;i<16;i++) { int x=a.v[i],y=b.v[i],sx=(int8_t)x,sy=(int8_t)y; \
        (void)x;(void)y;(void)sx;(void)sy; d.v[i]=(uint8_t)(expr); } pb(c,RT,d); NEXT; }
#define VH(name,expr) OP(name) { V16 a=vh(c,RA),b=vh(c,RB),d; \
    for (unsigned i=0;i<8;i++) { int x=a.v[i],y=b.v[i],sx=(int16_t)x,sy=(int16_t)y; \
        (void)x;(void)y;(void)sx;(void)sy; d.v[i]=(uint16_t)(expr); } ph(c,RT,d); NEXT; }
#define VW(name,expr) OP(name) { V32 a=vw(c,RA),b=vw(c,RB),d; \
    for (unsigned i=0;i<4;i++) { int64_t x=a.v[i],y=b.v[i],sx=(int32_t)x,sy=(int32_t)y; \
        (void)x;(void)y;(void)sx;(void)sy; d.v[i]=(uint32_t)(expr); } pw(c,RT,d); NEXT; }
#define MAX2(p,q) ((p)>(q)?(p):(q))
#define MIN2(p,q) ((p)<(q)?(p):(q))
VB(vaddubm,x+y) VH(vadduhm,x+y) VW(vadduwm,x+y)
VB(vsububm,x-y) VH(vsubuhm,x-y) VW(vsubuwm,x-y)
VB(vaddubs,clampu(c,x+y,255)) VH(vadduhs,clampu(c,x+y,65535)) VW(vadduws,clampu(c,x+y,UINT32_MAX))
VB(vsububs,clampu(c,x-y,255)) VH(vsubuhs,clampu(c,x-y,65535)) VW(vsubuws,clampu(c,x-y,UINT32_MAX))
VB(vaddsbs,clamp(c,sx+sy,-128,127)) VH(vaddshs,clamp(c,sx+sy,-32768,32767))
VW(vaddsws,clamp(c,sx+sy,INT32_MIN,INT32_MAX))
VB(vsubsbs,clamp(c,sx-sy,-128,127)) VH(vsubshs,clamp(c,sx-sy,-32768,32767))
VW(vsubsws,clamp(c,sx-sy,INT32_MIN,INT32_MAX))
VW(vaddcuw,(x+y)>>32) VW(vsubcuw,x>=y)
VB(vavgub,(x+y+1)>>1) VH(vavguh,(x+y+1)>>1) VW(vavguw,(x+y+1)>>1)
VB(vavgsb,(sx+sy+1)>>1) VH(vavgsh,(sx+sy+1)>>1) VW(vavgsw,(sx+sy+1)>>1)
VB(vmaxub,MAX2(x,y)) VH(vmaxuh,MAX2(x,y)) VW(vmaxuw,MAX2(x,y))
VB(vmaxsb,MAX2(sx,sy)) VH(vmaxsh,MAX2(sx,sy)) VW(vmaxsw,MAX2(sx,sy))
VB(vminub,MIN2(x,y)) VH(vminuh,MIN2(x,y)) VW(vminuw,MIN2(x,y))
VB(vminsb,MIN2(sx,sy)) VH(vminsh,MIN2(sx,sy)) VW(vminsw,MIN2(sx,sy))
VB(vrlb,(x<<(y&7))|(x>>(8-(y&7)))) VH(vrlh,(x<<(y&15))|(x>>(16-(y&15))))
VW(vrlw,(x<<(y&31))|(x>>(32-(y&31))))
VB(vslb,x<<(y&7)) VH(vslh,x<<(y&15)) VW(vslw,x<<(y&31))
VB(vsrb,x>>(y&7)) VH(vsrh,x>>(y&15)) VW(vsrw,x>>(y&31))
VB(vsrab,sx>>(y&7)) VH(vsrah,sx>>(y&15)) VW(vsraw,sx>>(y&31))
VB(vand,x&y) VB(vandc,x&~y) VB(vor,x|y) VB(vxor,x^y) VB(vnor,~(x|y))

// Comparisons share the CR6 summary: all true (8), none true (2).
#define SUMMARY(all,any) do { if (op&1024) \
    c->cr=(c->cr&~0xf0u)|((all)?0x80u:0)|((any)?0:0x20u); } while (0)
#define VC(name,kind,n,m,mask,test) OP(name) { kind a=m(c,RA),b=m(c,RB),d; int all=1,any=0; \
    for (unsigned i=0;i<n;i++) { int64_t x=a.v[i],y=b.v[i]; int r=(test); \
        all&=r; any|=r; d.v[i]=r?mask:0; } SUMMARY(all,any); p##m(c,RT,d); NEXT; }
#define pvb pb
#define pvh ph
#define pvw pw
VC(vcmpequb,V8,16,vb,255,x==y) VC(vcmpequh,V16,8,vh,65535,x==y) VC(vcmpequw,V32,4,vw,UINT32_MAX,x==y)
VC(vcmpgtub,V8,16,vb,255,x>y) VC(vcmpgtuh,V16,8,vh,65535,x>y) VC(vcmpgtuw,V32,4,vw,UINT32_MAX,x>y)
VC(vcmpgtsb,V8,16,vb,255,(int8_t)x>(int8_t)y) VC(vcmpgtsh,V16,8,vh,65535,(int16_t)x>(int16_t)y)
VC(vcmpgtsw,V32,4,vw,UINT32_MAX,(int32_t)x>(int32_t)y)
#define VCF(name,test) OP(name) { VF a=vf(c,RA),b=vf(c,RB); V32 d; int all=1,any=0; \
    for (unsigned i=0;i<4;i++) { float x=a.v[i],y=b.v[i]; int r=(test); \
        all&=r; any|=r; d.v[i]=r?UINT32_MAX:0; } SUMMARY(all,any); pw(c,RT,d); NEXT; }
VCF(vcmpeqfp,x==y) VCF(vcmpgefp,x>=y) VCF(vcmpgtfp,x>y)
OP(vcmpbfp) {
    VF a=vf(c,RA),b=vf(c,RB);
    V32 d;
    uint32_t any=0;
    for (unsigned i=0;i<4;i++) {
        d.v[i]=(a.v[i]<=b.v[i]?0:0x80000000u)|(a.v[i]>= -b.v[i]?0:0x40000000u);
        any|=d.v[i];
    }
    if (op&1024) c->cr=(c->cr&~0xf0u)|(any?0:0x20u);
    pw(c,RT,d); NEXT;
}

#define VF2(name,expr) OP(name) { VF a=vf(c,RA),b=vf(c,RB); V32 d; \
    for (unsigned i=0;i<4;i++) { float x=a.v[i],y=b.v[i]; d.v[i]=lane(c,(expr),x,y,y); } pw(c,RT,d); NEXT; }
#define VF1(name,expr) OP(name) { VF b=vf(c,RB); V32 d; \
    for (unsigned i=0;i<4;i++) { float y=b.v[i]; d.v[i]=lane(c,(expr),y,y,y); } pw(c,RT,d); NEXT; }
VF2(vaddfp,x+y) VF2(vsubfp,x-y)
VF2(vmaxfp,x!=x || y!=y?NAN:x==y?(signbit(x)?y:x):x>y?x:y)
VF2(vminfp,x!=x || y!=y?NAN:x==y?(signbit(x)?x:y):x<y?x:y)
static float nearest(float y) { return (float)round_mode(y,0); }
VF1(vrfin,nearest(y)) VF1(vrfiz,truncf(y)) VF1(vrfip,ceilf(y)) VF1(vrfim,floorf(y))
VF1(vrefp,1.f/y) VF1(vrsqrtefp,y==0?copysignf(INFINITY,y):1.f/sqrtf(y))
VF1(vexptefp,exp2f(y)) VF1(vlogefp,log2f(y))
OP(vmaddfp) {
    VF a=vf(c,RA),b=vf(c,RB),m=vf(c,RC);
    V32 d;
    for (unsigned i=0;i<4;i++) d.v[i]=lane(c,fmaf(a.v[i],m.v[i],b.v[i]),a.v[i],b.v[i],m.v[i]);
    pw(c,RT,d); NEXT;
}
OP(vnmsubfp) {
    VF a=vf(c,RA),b=vf(c,RB),m=vf(c,RC);
    V32 d;
    for (unsigned i=0;i<4;i++) d.v[i]=lane(c,-fmaf(a.v[i],m.v[i],-b.v[i]),a.v[i],b.v[i],m.v[i]);
    pw(c,RT,d); NEXT;
}
OP(vcfux) { V32 b=vw(c,RB),d; for (unsigned i=0;i<4;i++) d.v[i]=asu(ldexpf((float)b.v[i],-(int)RA)); pw(c,RT,d); NEXT; }
OP(vcfsx) { V32 b=vw(c,RB),d; for (unsigned i=0;i<4;i++) d.v[i]=asu(ldexpf((float)(int32_t)b.v[i],-(int)RA)); pw(c,RT,d); NEXT; }
OP(vctuxs) {
    VF b=vf(c,RB); V32 d;
    for (unsigned i=0;i<4;i++) {
        double v=ldexp(b.v[i],(int)RA);
        if (v!=v) { d.v[i]=0; c->vsat=1; }
        else if (v>=0x1p32) { d.v[i]=UINT32_MAX; c->vsat=1; }
        else if (v<=-1) { d.v[i]=0; c->vsat=1; }
        else d.v[i]=v<0?0:(uint32_t)v;
    }
    pw(c,RT,d); NEXT;
}
OP(vctsxs) {
    VF b=vf(c,RB); V32 d;
    for (unsigned i=0;i<4;i++) {
        double v=ldexp(b.v[i],(int)RA);
        if (v!=v) { d.v[i]=0; c->vsat=1; }
        else if (v>=0x1p31) { d.v[i]=INT32_MAX; c->vsat=1; }
        else if (v< -0x1p31) { d.v[i]=0x80000000u; c->vsat=1; }
        else d.v[i]=(uint32_t)(int32_t)v;
    }
    pw(c,RT,d); NEXT;
}

// Multiplies and sums
OP(vmhaddshs) { V16 a=vh(c,RA),b=vh(c,RB),m=vh(c,RC),d;
    for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)clamp(c,(((int32_t)(int16_t)a.v[i]*(int16_t)b.v[i])>>15)+(int16_t)m.v[i],-32768,32767);
    ph(c,RT,d); NEXT; }
OP(vmhraddshs) { V16 a=vh(c,RA),b=vh(c,RB),m=vh(c,RC),d;
    for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)clamp(c,(((int64_t)(int16_t)a.v[i]*(int16_t)b.v[i]+0x4000)>>15)+(int16_t)m.v[i],-32768,32767);
    ph(c,RT,d); NEXT; }
OP(vmladduhm) { V16 a=vh(c,RA),b=vh(c,RB),m=vh(c,RC),d;
    for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)((uint32_t)a.v[i]*b.v[i]+m.v[i]);
    ph(c,RT,d); NEXT; }
OP(vmsumubm) { V8 a=vb(c,RA),b=vb(c,RB); V32 d=vw(c,RC);
    for (unsigned i=0;i<16;i++) d.v[i/4]+=(uint32_t)a.v[i]*b.v[i];
    pw(c,RT,d); NEXT; }
OP(vmsummbm) { V8 a=vb(c,RA),b=vb(c,RB); V32 d=vw(c,RC);
    for (unsigned i=0;i<16;i++) d.v[i/4]+=(uint32_t)((int8_t)a.v[i]*b.v[i]);
    pw(c,RT,d); NEXT; }
OP(vmsumuhm) { V16 a=vh(c,RA),b=vh(c,RB); V32 d=vw(c,RC);
    for (unsigned i=0;i<8;i++) d.v[i/2]+=(uint32_t)a.v[i]*b.v[i];
    pw(c,RT,d); NEXT; }
OP(vmsumshm) { V16 a=vh(c,RA),b=vh(c,RB); V32 d=vw(c,RC);
    for (unsigned i=0;i<8;i++) d.v[i/2]+=(uint32_t)((int32_t)(int16_t)a.v[i]*(int16_t)b.v[i]);
    pw(c,RT,d); NEXT; }
OP(vmsumuhs) { V16 a=vh(c,RA),b=vh(c,RB); V32 d=vw(c,RC);
    for (unsigned i=0;i<4;i++) d.v[i]=clampu(c,(int64_t)d.v[i]+(uint32_t)a.v[2*i]*b.v[2*i]+(uint32_t)a.v[2*i+1]*b.v[2*i+1],UINT32_MAX);
    pw(c,RT,d); NEXT; }
OP(vmsumshs) { V16 a=vh(c,RA),b=vh(c,RB); V32 d=vw(c,RC);
    for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)clamp(c,(int64_t)(int32_t)d.v[i]+(int64_t)(int16_t)a.v[2*i]*(int16_t)b.v[2*i]+
        (int64_t)(int16_t)a.v[2*i+1]*(int16_t)b.v[2*i+1],INT32_MIN,INT32_MAX);
    pw(c,RT,d); NEXT; }
#define VMULB(name,off,type) OP(name) { V8 a=vb(c,RA),b=vb(c,RB); V16 d; \
    for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)((type)a.v[2*i+off]*(type)b.v[2*i+off]); ph(c,RT,d); NEXT; }
#define VMULH(name,off,type,wide) OP(name) { V16 a=vh(c,RA),b=vh(c,RB); V32 d; \
    for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)((wide)(type)a.v[2*i+off]*(wide)(type)b.v[2*i+off]); pw(c,RT,d); NEXT; }
VMULB(vmuleub,0,uint8_t) VMULB(vmuloub,1,uint8_t) VMULB(vmulesb,0,int8_t) VMULB(vmulosb,1,int8_t)
VMULH(vmuleuh,0,uint16_t,uint32_t) VMULH(vmulouh,1,uint16_t,uint32_t)
VMULH(vmulesh,0,int16_t,int32_t) VMULH(vmulosh,1,int16_t,int32_t)
OP(vsum4ubs) { V8 a=vb(c,RA); V32 d=vw(c,RB);
    for (unsigned i=0;i<4;i++) d.v[i]=clampu(c,(int64_t)d.v[i]+a.v[4*i]+a.v[4*i+1]+a.v[4*i+2]+a.v[4*i+3],UINT32_MAX);
    pw(c,RT,d); NEXT; }
OP(vsum4sbs) { V8 a=vb(c,RA); V32 d=vw(c,RB);
    for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)clamp(c,(int64_t)(int32_t)d.v[i]+(int8_t)a.v[4*i]+(int8_t)a.v[4*i+1]+
        (int8_t)a.v[4*i+2]+(int8_t)a.v[4*i+3],INT32_MIN,INT32_MAX);
    pw(c,RT,d); NEXT; }
OP(vsum4shs) { V16 a=vh(c,RA); V32 d=vw(c,RB);
    for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)clamp(c,(int64_t)(int32_t)d.v[i]+(int16_t)a.v[2*i]+(int16_t)a.v[2*i+1],INT32_MIN,INT32_MAX);
    pw(c,RT,d); NEXT; }
OP(vsum2sws) { V32 a=vw(c,RA),b=vw(c,RB),d={{0}};
    for (unsigned i=0;i<2;i++) d.v[2*i+1]=(uint32_t)clamp(c,(int64_t)(int32_t)b.v[2*i+1]+(int32_t)a.v[2*i]+(int32_t)a.v[2*i+1],INT32_MIN,INT32_MAX);
    pw(c,RT,d); NEXT; }
OP(vsumsws) { V32 a=vw(c,RA),b=vw(c,RB),d={{0}};
    int64_t v=(int32_t)b.v[3];
    for (unsigned i=0;i<4;i++) v+=(int32_t)a.v[i];
    d.v[3]=(uint32_t)clamp(c,v,INT32_MIN,INT32_MAX);
    pw(c,RT,d); NEXT; }

// Permutes, merges, packs
OP(vperm) { V8 a=vb(c,RA),b=vb(c,RB),m=vb(c,RC),d;
    for (unsigned i=0;i<16;i++) { unsigned k=m.v[i]&31; d.v[i]=k<16?a.v[k]:b.v[k-16]; }
    pb(c,RT,d); NEXT; }
OP(vsel) { V8 a=vb(c,RA),b=vb(c,RB),m=vb(c,RC),d;
    for (unsigned i=0;i<16;i++) d.v[i]=(a.v[i]&~m.v[i])|(b.v[i]&m.v[i]);
    pb(c,RT,d); NEXT; }
OP(vsldoi) { uint8_t t[32]; V8 d;
    memcpy(t,c->vr[RA],16); memcpy(t+16,c->vr[RB],16);
    memcpy(&d,t+(RC&15),16); pb(c,RT,d); NEXT; }
static void merge(Ppu *c,uint32_t op,unsigned n,unsigned from) {
    V8 a=vb(c,RA),b=vb(c,RB),d;
    for (unsigned i=0;i<16;i++) {
        unsigned k=i/n,byte=i%n,src=from+(k/2)*n+byte;
        d.v[i]=k&1?b.v[src]:a.v[src];
    }
    pb(c,RT,d);
}
OP(vmrghb) { merge(c,op,1,0); NEXT; } OP(vmrghh) { merge(c,op,2,0); NEXT; } OP(vmrghw) { merge(c,op,4,0); NEXT; }
OP(vmrglb) { merge(c,op,1,8); NEXT; } OP(vmrglh) { merge(c,op,2,8); NEXT; } OP(vmrglw) { merge(c,op,4,8); NEXT; }
static void splat(Ppu *c,uint32_t op,unsigned n,unsigned at) {
    V8 b=vb(c,RB),d;
    for (unsigned i=0;i<16;i++) d.v[i]=b.v[at*n+i%n];
    pb(c,RT,d);
}
OP(vspltb) { splat(c,op,1,RA&15); NEXT; } OP(vsplth) { splat(c,op,2,RA&7); NEXT; } OP(vspltw) { splat(c,op,4,RA&3); NEXT; }
#define IMM5 ((int)(RA^16)-16)
OP(vspltisb) { memset(c->vr[RT],IMM5,16); NEXT; }
OP(vspltish) { V16 d; for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)IMM5; ph(c,RT,d); NEXT; }
OP(vspltisw) { V32 d; for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)IMM5; pw(c,RT,d); NEXT; }
#define PACKH(name,expr) OP(name) { V16 s[2]; V8 d; s[0]=vh(c,RA); s[1]=vh(c,RB); \
    for (unsigned i=0;i<16;i++) { int x=s[i/8].v[i%8]; d.v[i]=(uint8_t)(expr); } pb(c,RT,d); NEXT; }
#define PACKW(name,expr) OP(name) { V32 s[2]; V16 d; s[0]=vw(c,RA); s[1]=vw(c,RB); \
    for (unsigned i=0;i<8;i++) { int64_t x=s[i/4].v[i%4]; d.v[i]=(uint16_t)(expr); } ph(c,RT,d); NEXT; }
PACKH(vpkuhum,x) PACKH(vpkuhus,clampu(c,x,255))
PACKH(vpkshus,clampu(c,(int16_t)x,255)) PACKH(vpkshss,clamp(c,(int16_t)x,-128,127))
PACKW(vpkuwum,x) PACKW(vpkuwus,clampu(c,x,65535))
PACKW(vpkswus,clampu(c,(int32_t)x,65535)) PACKW(vpkswss,clamp(c,(int32_t)x,-32768,32767))
PACKW(vpkpx,((x>>9)&0xfc00)|((x>>6)&0x3e0)|((x>>3)&0x1f))
OP(vupkhsb) { V8 b=vb(c,RB); V16 d; for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)(int8_t)b.v[i]; ph(c,RT,d); NEXT; }
OP(vupklsb) { V8 b=vb(c,RB); V16 d; for (unsigned i=0;i<8;i++) d.v[i]=(uint16_t)(int8_t)b.v[8+i]; ph(c,RT,d); NEXT; }
OP(vupkhsh) { V16 b=vh(c,RB); V32 d; for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)(int16_t)b.v[i]; pw(c,RT,d); NEXT; }
OP(vupklsh) { V16 b=vh(c,RB); V32 d; for (unsigned i=0;i<4;i++) d.v[i]=(uint32_t)(int16_t)b.v[4+i]; pw(c,RT,d); NEXT; }
static uint32_t pixel(unsigned v) {
    return (v&0x8000?0xff000000u:0)|((v>>10)&31)<<16|((v>>5)&31)<<8|(v&31);
}
OP(vupkhpx) { V16 b=vh(c,RB); V32 d; for (unsigned i=0;i<4;i++) d.v[i]=pixel(b.v[i]); pw(c,RT,d); NEXT; }
OP(vupklpx) { V16 b=vh(c,RB); V32 d; for (unsigned i=0;i<4;i++) d.v[i]=pixel(b.v[4+i]); pw(c,RT,d); NEXT; }

// Whole-register shifts
OP(vsl) { V8 a=vb(c,RA),d; unsigned n=c->vr[RB][15]&7;
    for (unsigned i=0;i<16;i++) d.v[i]=(uint8_t)(a.v[i]<<n|(i<15?a.v[i+1]>>(8-n):0));
    pb(c,RT,d); NEXT; }
OP(vsr) { V8 a=vb(c,RA),d; unsigned n=c->vr[RB][15]&7;
    for (unsigned i=0;i<16;i++) d.v[i]=(uint8_t)(a.v[i]>>n|(i?a.v[i-1]<<(8-n):0));
    pb(c,RT,d); NEXT; }
OP(vslo) { V8 a=vb(c,RA),d; unsigned n=(c->vr[RB][15]>>3)&15;
    for (unsigned i=0;i<16;i++) d.v[i]=i+n<16?a.v[i+n]:0;
    pb(c,RT,d); NEXT; }
OP(vsro) { V8 a=vb(c,RA),d; unsigned n=(c->vr[RB][15]>>3)&15;
    for (unsigned i=0;i<16;i++) d.v[i]=i>=n?a.v[i-n]:0;
    pb(c,RT,d); NEXT; }
OP(mfvscr) { V32 d={{0,0,0,(uint32_t)c->vnj<<16|c->vsat}}; pw(c,RT,d); NEXT; }
OP(mtvscr) { V32 b=vw(c,RB); c->vnj=(b.v[3]>>16)&1; c->vsat=b.v[3]&1; NEXT; }

// Transfers. lvx and stvx ignore the low address bits.
OP(lvsl) { unsigned n=(unsigned)EA_X&15; for (unsigned i=0;i<16;i++) c->vr[RT][i]=(uint8_t)(n+i); NEXT; }
OP(lvsr) { unsigned n=(unsigned)EA_X&15; for (unsigned i=0;i<16;i++) c->vr[RT][i]=(uint8_t)(16-n+i); NEXT; }
OP(lvx) {
    const uint8_t *p=ppu_at(c,EA_X&~UINT64_C(15),16);
    if (!p) return PPU_BAD_ADDRESS;
    memcpy(c->vr[RT],p,16); NEXT;
}
OP(stvx) {
    uint64_t a=EA_X&~UINT64_C(15);
    uint8_t *p=ppu_at(c,a,16);
    if (!p) return PPU_BAD_ADDRESS;
    memcpy(p,c->vr[RT],16); return stored(c,a,16);
}
// Element loads leave the other lanes undefined. Loading the whole quadword is a legal result.
OP(lvebx) { return op_lvx(c,op); }
OP(lvehx) { return op_lvx(c,op); }
OP(lvewx) { return op_lvx(c,op); }
static PpuStatus store_element(Ppu *c,uint32_t op,unsigned n) {
    uint64_t a=EA_X&~(uint64_t)(n-1);
    uint8_t *p=ppu_at(c,a,n);
    if (!p) return PPU_BAD_ADDRESS;
    memcpy(p,c->vr[RT]+(a&15),n); return stored(c,a,n);
}
OP(stvebx) { return store_element(c,op,1); }
OP(stvehx) { return store_element(c,op,2); }
OP(stvewx) { return store_element(c,op,4); }
OP(lvlx) {
    uint64_t a=EA_X; unsigned n=16-((unsigned)a&15);
    const uint8_t *p=ppu_at(c,a,n);
    if (!p) return PPU_BAD_ADDRESS;
    memset(c->vr[RT],0,16); memcpy(c->vr[RT],p,n); NEXT;
}
OP(lvrx) {
    uint64_t a=EA_X; unsigned n=(unsigned)a&15;
    const uint8_t *p=n?ppu_at(c,a-n,n):NULL;
    if (n && !p) return PPU_BAD_ADDRESS;
    memset(c->vr[RT],0,16);
    if (n) memcpy(c->vr[RT]+16-n,p,n);
    NEXT;
}
OP(stvlx) {
    uint64_t a=EA_X; unsigned n=16-((unsigned)a&15);
    uint8_t *p=ppu_at(c,a,n);
    if (!p) return PPU_BAD_ADDRESS;
    memcpy(p,c->vr[RT],n); return stored(c,a,n);
}
OP(stvrx) {
    uint64_t a=EA_X; unsigned n=(unsigned)a&15;
    if (!n) NEXT;
    uint8_t *p=ppu_at(c,a-n,n);
    if (!p) return PPU_BAD_ADDRESS;
    memcpy(p,c->vr[RT]+16-n,n); return stored(c,a-n,n);
}

static PpuFn decode_vmx(uint32_t op) {
    switch (op&63) {
    case 32: return op_vmhaddshs; case 33: return op_vmhraddshs; case 34: return op_vmladduhm;
    case 36: return op_vmsumubm; case 37: return op_vmsummbm; case 38: return op_vmsumuhm;
    case 39: return op_vmsumuhs; case 40: return op_vmsumshm; case 41: return op_vmsumshs;
    case 42: return op_vsel; case 43: return op_vperm; case 44: return op_vsldoi;
    case 46: return op_vmaddfp; case 47: return op_vnmsubfp;
    }
    if ((op&63)==6) switch ((op>>6)&15) {
    case 0: return op_vcmpequb; case 1: return op_vcmpequh; case 2: return op_vcmpequw; case 3: return op_vcmpeqfp;
    case 7: return op_vcmpgefp; case 8: return op_vcmpgtub; case 9: return op_vcmpgtuh; case 10: return op_vcmpgtuw;
    case 11: return op_vcmpgtfp; case 12: return op_vcmpgtsb; case 13: return op_vcmpgtsh; case 14: return op_vcmpgtsw;
    case 15: return op_vcmpbfp;
    default: return NULL;
    }
    switch (op&2047) {
#define X(code,name) case code: return op_##name;
    X(0x000,vaddubm) X(0x002,vmaxub) X(0x004,vrlb) X(0x008,vmuloub) X(0x00a,vaddfp) X(0x00c,vmrghb) X(0x00e,vpkuhum)
    X(0x040,vadduhm) X(0x042,vmaxuh) X(0x044,vrlh) X(0x048,vmulouh) X(0x04a,vsubfp) X(0x04c,vmrghh) X(0x04e,vpkuwum)
    X(0x080,vadduwm) X(0x082,vmaxuw) X(0x084,vrlw) X(0x08c,vmrghw) X(0x08e,vpkuhus) X(0x0ce,vpkuwus)
    X(0x102,vmaxsb) X(0x104,vslb) X(0x108,vmulosb) X(0x10a,vrefp) X(0x10c,vmrglb) X(0x10e,vpkshus)
    X(0x142,vmaxsh) X(0x144,vslh) X(0x148,vmulosh) X(0x14a,vrsqrtefp) X(0x14c,vmrglh) X(0x14e,vpkswus)
    X(0x180,vaddcuw) X(0x182,vmaxsw) X(0x184,vslw) X(0x18a,vexptefp) X(0x18c,vmrglw) X(0x18e,vpkshss)
    X(0x1c4,vsl) X(0x1ca,vlogefp) X(0x1ce,vpkswss) X(0x200,vaddubs) X(0x202,vminub) X(0x204,vsrb)
    X(0x208,vmuleub) X(0x20a,vrfin) X(0x20c,vspltb) X(0x20e,vupkhsb) X(0x240,vadduhs) X(0x242,vminuh)
    X(0x244,vsrh) X(0x248,vmuleuh) X(0x24a,vrfiz) X(0x24c,vsplth) X(0x24e,vupkhsh) X(0x280,vadduws)
    X(0x282,vminuw) X(0x284,vsrw) X(0x28a,vrfip) X(0x28c,vspltw) X(0x28e,vupklsb) X(0x2c4,vsr) X(0x2ca,vrfim)
    X(0x2ce,vupklsh) X(0x300,vaddsbs) X(0x302,vminsb) X(0x304,vsrab) X(0x308,vmulesb) X(0x30a,vcfux)
    X(0x30c,vspltisb) X(0x30e,vpkpx) X(0x340,vaddshs) X(0x342,vminsh) X(0x344,vsrah) X(0x348,vmulesh)
    X(0x34a,vcfsx) X(0x34c,vspltish) X(0x34e,vupkhpx) X(0x380,vaddsws) X(0x382,vminsw) X(0x384,vsraw)
    X(0x38a,vctuxs) X(0x38c,vspltisw) X(0x3ca,vctsxs) X(0x3ce,vupklpx) X(0x400,vsububm) X(0x402,vavgub)
    X(0x404,vand) X(0x40a,vmaxfp) X(0x40c,vslo) X(0x440,vsubuhm) X(0x442,vavguh) X(0x444,vandc) X(0x44a,vminfp)
    X(0x44c,vsro) X(0x480,vsubuwm) X(0x482,vavguw) X(0x484,vor) X(0x4c4,vxor) X(0x502,vavgsb) X(0x504,vnor)
    X(0x542,vavgsh) X(0x580,vsubcuw) X(0x582,vavgsw) X(0x600,vsububs) X(0x604,mfvscr) X(0x608,vsum4ubs)
    X(0x640,vsubuhs) X(0x644,mtvscr) X(0x648,vsum4shs) X(0x680,vsubuws) X(0x688,vsum2sws) X(0x700,vsubsbs)
    X(0x708,vsum4sbs) X(0x740,vsubshs) X(0x780,vsubsws) X(0x788,vsumsws)
#undef X
    default: return NULL;
    }
}
