// SPDX-License-Identifier: MIT
// SPIR-V generator for decoded RSX programs.
#include "rsx_spirv.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
typedef struct { uint32_t *w; size_t n,cap; int failed; } Words;
typedef struct {
    Words decorate,global,code;
    uint32_t next,interface[48];
    unsigned interfaces;
    struct { uint32_t type,bits,id; } constant[1200];
    unsigned constants;
    const RsxProgram *p;
    const RsxShaderKey *key;
    uint32_t t_void,t_bool,t_float,t_int,t_uint,t_v2,t_v3,t_v4,t_b4,t_u4,t_u2,t_i4,t_fn;
    uint32_t p_private,p_input,p_output,p_uniform4,p_uniform1,p_uniformu; // pointers to vec4, float, uint
    uint32_t ext,ubo;
    uint32_t input[16],temp[48],half[96],cc[2],output[16],sampler[16],sampled[5];
    uint8_t full_used[48],half_used[48]; // register pairs seen through each view
    uint32_t address[2],texarray,counter,killed,frag_coord,front;
    const char *error;
    int vertex;
} B;
static void put(Words *o,uint32_t v) {
    if (o->n==o->cap) {
        size_t cap=o->cap?o->cap*2:1024;
        uint32_t *w=realloc(o->w,cap*4);
        if (!w) { o->failed=1; return; }
        o->w=w; o->cap=cap;
    }
    o->w[o->n++]=v;
}
static void vput(Words *o,unsigned op,uint32_t type,uint32_t id,unsigned n,va_list a) {
    put(o,(1+(type!=0)+(id!=0)+n)<<16|op);
    if (type) put(o,type);
    if (id) put(o,id);
    while (n--) put(o,va_arg(a,uint32_t));
}
static uint32_t def(B *b,unsigned op,uint32_t type,unsigned n,...) { // value in the function body
    va_list a; va_start(a,n);
    uint32_t id=b->next++;
    vput(&b->code,op,type,id,n,a);
    va_end(a);
    return id;
}
static void code(B *b,unsigned op,unsigned n,...) { va_list a; va_start(a,n); vput(&b->code,op,0,0,n,a); va_end(a); }
static uint32_t global(B *b,unsigned op,uint32_t type,unsigned n,...) {
    va_list a; va_start(a,n);
    uint32_t id=b->next++;
    vput(&b->global,op,type,id,n,a);
    va_end(a);
    return id;
}
static void decorate(B *b,unsigned op,unsigned n,...) { va_list a; va_start(a,n); vput(&b->decorate,op,0,0,n,a); va_end(a); }
static uint32_t constant(B *b,uint32_t type,uint32_t bits) {
    for (unsigned i=0;i<b->constants;i++) if (b->constant[i].type==type && b->constant[i].bits==bits) return b->constant[i].id;
    if (b->constants==sizeof b->constant/sizeof *b->constant) { b->error="too many constants"; return b->constant[0].id; }
    uint32_t id=global(b,43,type,1,bits);
    b->constant[b->constants].type=type; b->constant[b->constants].bits=bits; b->constant[b->constants++].id=id;
    return id;
}
static uint32_t cf(B *b,float f) { uint32_t v; memcpy(&v,&f,4); return constant(b,b->t_float,v); }
static uint32_t ci(B *b,int v) { return constant(b,b->t_int,(uint32_t)v); }
static uint32_t cu(B *b,uint32_t v) { return constant(b,b->t_uint,v); }
static uint32_t c4(B *b,float f) {
    uint32_t v; memcpy(&v,&f,4);
    for (unsigned i=0;i<b->constants;i++) if (b->constant[i].type==b->t_v4 && b->constant[i].bits==v) return b->constant[i].id;
    uint32_t k=cf(b,f),id=global(b,44,b->t_v4,4,k,k,k,k);
    if (b->constants<sizeof b->constant/sizeof *b->constant) { b->constant[b->constants].type=b->t_v4; b->constant[b->constants].bits=v; b->constant[b->constants++].id=id; }
    return id;
}
// Shorthand for the operations used below
static uint32_t ext(B *b,uint32_t type,unsigned fn,unsigned n,uint32_t x,uint32_t y,uint32_t z) {
    return n==1?def(b,12,type,3,b->ext,fn,x):n==2?def(b,12,type,4,b->ext,fn,x,y):def(b,12,type,5,b->ext,fn,x,y,z);
}
enum { G_ROUND=1,G_FABS=4,G_FSIGN=6,G_FLOOR=8,G_FRACT=10,G_SIN=13,G_COS=14,G_POW=26,G_EXP2=29,G_LOG2=30,G_SQRT=31,G_ISQRT=32,G_FMIN=79,G_FMAX=80,G_FCLAMP=81,G_PACKHALF=58,G_UNPACKHALF=62 };
static uint32_t F1(B *b,unsigned fn,uint32_t x) { return ext(b,b->t_float,fn,1,x,0,0); }
static uint32_t V1(B *b,unsigned fn,uint32_t x) { return ext(b,b->t_v4,fn,1,x,0,0); }
static uint32_t load(B *b,uint32_t type,uint32_t ptr) { return def(b,61,type,1,ptr); }
static void store(B *b,uint32_t ptr,uint32_t v) { code(b,62,2,ptr,v); }
static uint32_t part(B *b,uint32_t v,unsigned i) { return def(b,81,b->t_float,2,v,i); }
static uint32_t make(B *b,uint32_t x,uint32_t y,uint32_t z,uint32_t w) { return def(b,80,b->t_v4,4,x,y,z,w); }
static uint32_t splat(B *b,uint32_t x) { return make(b,x,x,x,x); }
static uint32_t fadd(B *b,uint32_t x,uint32_t y) { return def(b,129,b->t_float,2,x,y); }
static uint32_t fsub(B *b,uint32_t x,uint32_t y) { return def(b,131,b->t_float,2,x,y); }
static uint32_t fmul(B *b,uint32_t x,uint32_t y) { return def(b,133,b->t_float,2,x,y); }
static uint32_t fdiv(B *b,uint32_t x,uint32_t y) { return def(b,136,b->t_float,2,x,y); }
static uint32_t vadd(B *b,uint32_t x,uint32_t y) { return def(b,129,b->t_v4,2,x,y); }
static uint32_t vsub(B *b,uint32_t x,uint32_t y) { return def(b,131,b->t_v4,2,x,y); }
static uint32_t vmul(B *b,uint32_t x,uint32_t y) { return def(b,133,b->t_v4,2,x,y); }
static uint32_t vclamp(B *b,uint32_t x,float lo,float hi) { return ext(b,b->t_v4,G_FCLAMP,3,x,c4(b,lo),c4(b,hi)); }
static uint32_t fclamp(B *b,uint32_t x,float lo,float hi) { return ext(b,b->t_float,G_FCLAMP,3,x,cf(b,lo),cf(b,hi)); }
static uint32_t pick(B *b,uint32_t type,uint32_t test,uint32_t yes,uint32_t no) { return def(b,169,type,3,test,yes,no); }
static uint32_t greater(B *b,uint32_t x,float y) { return def(b,186,b->t_bool,2,x,cf(b,y)); }
static uint32_t asuint(B *b,uint32_t x) { return def(b,124,b->t_uint,1,x); }
static uint32_t asfloat(B *b,uint32_t x) { return def(b,124,b->t_float,1,x); }
static uint32_t label(B *b) { return b->next++; }
static void begin(B *b,uint32_t l) { code(b,248,1,l); }
static uint32_t dot(B *b,uint32_t x,uint32_t y,unsigned n) {
    if (n==4) return def(b,148,b->t_float,2,x,y);
    uint32_t s=fmul(b,part(b,x,0),part(b,y,0));
    for (unsigned i=1;i<n;i++) s=fadd(b,s,fmul(b,part(b,x,i),part(b,y,i)));
    return s;
}
static uint32_t field(B *b,unsigned member,uint32_t index,int indexed) { // vec4 of the uniform block
    uint32_t ptr=indexed?def(b,65,b->p_uniform4,3,b->ubo,ci(b,(int)member),index):def(b,65,b->p_uniform4,2,b->ubo,ci(b,(int)member));
    return load(b,b->t_v4,ptr);
}

static uint32_t compute(B *b,const RsxInst *n,const uint32_t a[3]) {
    uint32_t x=a[0],y=a[1],z=a[2],s,one=c4(b,1),zero=c4(b,0),q[4];
    #define COMPARE(op) return pick(b,b->t_v4,def(b,op,b->t_b4,2,x,y),one,zero)
    switch (n->op) {
    case RSX_MOV: return x;
    case RSX_MUL: return vmul(b,x,y);
    case RSX_ADD: return vadd(b,x,y);
    case RSX_MAD: return vadd(b,vmul(b,x,y),z);
    case RSX_DP2: return splat(b,dot(b,x,y,2));
    case RSX_DP2A: return splat(b,fadd(b,dot(b,x,y,2),part(b,z,0)));
    case RSX_DP3: return splat(b,dot(b,x,y,3));
    case RSX_DP4: return splat(b,dot(b,x,y,4));
    case RSX_DPH: return splat(b,fadd(b,dot(b,x,y,3),part(b,y,3)));
    case RSX_DST: return make(b,cf(b,1),fmul(b,part(b,x,1),part(b,y,1)),part(b,x,2),part(b,y,3));
    case RSX_MIN: return ext(b,b->t_v4,G_FMIN,2,x,y,0);
    case RSX_MAX: return ext(b,b->t_v4,G_FMAX,2,x,y,0);
    case RSX_SLT: COMPARE(184);
    case RSX_SGE: COMPARE(190);
    case RSX_SLE: COMPARE(188);
    case RSX_SGT: COMPARE(186);
    case RSX_SNE: COMPARE(183);
    case RSX_SEQ: COMPARE(180);
    case RSX_SFL: return zero;
    case RSX_STR: return one;
    case RSX_SSG: return V1(b,G_FSIGN,x);
    case RSX_FRC: return vsub(b,x,V1(b,G_FLOOR,x));
    case RSX_FLR: case RSX_ARL: return V1(b,G_FLOOR,x);
    case RSX_RCP: return splat(b,fdiv(b,cf(b,1),part(b,x,0)));
    case RSX_RCC: return splat(b,fclamp(b,fdiv(b,cf(b,1),part(b,x,0)),5.42101e-20f,1.884467e19f));
    case RSX_RSQ: return splat(b,F1(b,G_ISQRT,F1(b,G_FABS,part(b,x,0))));
    case RSX_EXP: { uint32_t p=part(b,x,0),f=F1(b,G_FLOOR,p); return make(b,F1(b,G_EXP2,f),def(b,131,b->t_float,2,p,f),F1(b,G_EXP2,p),cf(b,1)); }
    case RSX_LOG: {
        uint32_t m=ext(b,b->t_float,G_FMAX,2,F1(b,G_FABS,part(b,x,0)),cf(b,0x1p-126f),0),l=F1(b,G_LOG2,m),f=F1(b,G_FLOOR,l);
        return make(b,f,def(b,133,b->t_float,2,m,F1(b,G_EXP2,def(b,127,b->t_float,1,f))),l,cf(b,1));
    }
    case RSX_EX2: return splat(b,F1(b,G_EXP2,part(b,x,0)));
    case RSX_LG2: { uint32_t p=part(b,x,0); return splat(b,F1(b,G_LOG2,b->vertex?ext(b,b->t_float,G_FMAX,2,p,cf(b,1e-10f),0):p)); }
    case RSX_SIN: return splat(b,F1(b,G_SIN,part(b,x,0)));
    case RSX_COS: return splat(b,F1(b,G_COS,part(b,x,0)));
    case RSX_POW: {
        uint32_t p=part(b,x,0),e=part(b,y,0),zeros=def(b,167,b->t_bool,2,def(b,180,b->t_bool,2,p,cf(b,0)),def(b,180,b->t_bool,2,e,cf(b,0)));
        return splat(b,pick(b,b->t_float,zeros,cf(b,1),F1(b,G_EXP2,fmul(b,e,F1(b,G_LOG2,p)))));
    }
    case RSX_LRP: return vadd(b,vmul(b,x,vsub(b,y,z)),z);
    case RSX_DIV: return def(b,136,b->t_v4,2,x,splat(b,part(b,y,0)));
    case RSX_DIVSQ: return pick(b,b->t_v4,def(b,180,b->t_b4,2,x,zero),zero,def(b,136,b->t_v4,2,x,splat(b,F1(b,G_SQRT,part(b,y,0)))));
    case RSX_LIT: {
        uint32_t power=fclamp(b,part(b,x,3),-127.9961f,127.9961f),d=ext(b,b->t_float,G_FMAX,2,part(b,x,0),cf(b,0),0),base=ext(b,b->t_float,G_FMAX,2,part(b,x,1),cf(b,0),0);
        uint32_t raised=pick(b,b->t_float,greater(b,base,0),ext(b,b->t_float,G_POW,2,ext(b,b->t_float,G_FMAX,2,base,cf(b,1e-38f),0),power,0),
            pick(b,b->t_float,def(b,180,b->t_bool,2,power,cf(b,0)),cf(b,1),cf(b,0)));
        return make(b,cf(b,1),d,pick(b,b->t_float,greater(b,part(b,x,0),0),raised,cf(b,0)),cf(b,1));
    }
    case RSX_LIF: { uint32_t d=part(b,x,1),lit=greater(b,d,0); return make(b,cf(b,1),pick(b,b->t_float,lit,d,cf(b,0)),pick(b,b->t_float,lit,F1(b,G_EXP2,part(b,x,3)),cf(b,0)),cf(b,1)); }
    case RSX_NRM: s=F1(b,G_ISQRT,dot(b,x,x,3)); s=vmul(b,x,splat(b,s)); return def(b,79,b->t_v4,6,s,s,0,1,2,2);
    case RSX_REFL: s=dot(b,x,y,4); return vsub(b,x,vmul(b,splat(b,fmul(b,cf(b,2),s)),y));
    case RSX_BEM:
        for (unsigned i=0;i<2;i++) q[i]=fadd(b,part(b,x,i),fadd(b,fmul(b,part(b,y,0),part(b,z,2*i)),fmul(b,part(b,y,1),part(b,z,2*i+1))));
        return make(b,q[0],q[1],q[0],q[1]);
    case RSX_PK2: return splat(b,asfloat(b,ext(b,b->t_uint,G_PACKHALF,1,def(b,79,b->t_v2,4,x,x,0,1),0,0)));
    case RSX_UP2: s=ext(b,b->t_v2,G_UNPACKHALF,1,asuint(b,part(b,x,0)),0,0); return def(b,79,b->t_v4,6,s,s,0,1,0,1);
    case RSX_PK4: case RSX_PKB: case RSX_PKG: case RSX_PK16: {
        int snorm=n->op==RSX_PK4,wide=n->op==RSX_PK16;
        uint32_t packed=cu(b,0);
        for (unsigned i=0;i<(wide?2u:4u);i++) {
            uint32_t c=fclamp(b,part(b,x,i),snorm?-1.f:0.f,1);
            if (n->op==RSX_PKG && i<3) c=pick(b,b->t_float,def(b,188,b->t_bool,2,c,cf(b,.0031308f)),fmul(b,c,cf(b,12.92f)),
                fsub(b,fmul(b,cf(b,1.055f),ext(b,b->t_float,G_POW,2,ext(b,b->t_float,G_FMAX,2,c,cf(b,1e-38f),0),cf(b,1/2.4f),0)),cf(b,.055f)));
            c=F1(b,G_ROUND,fmul(b,c,cf(b,snorm?127.f:wide?65535.f:255.f)));
            c=def(b,199,b->t_uint,2,def(b,124,b->t_uint,1,def(b,110,b->t_int,1,c)),cu(b,wide?65535:255));
            packed=def(b,197,b->t_uint,2,packed,def(b,196,b->t_uint,2,c,cu(b,(wide?16:8)*i)));
        }
        return splat(b,asfloat(b,packed));
    }
    case RSX_UP4: case RSX_UPB: case RSX_UPG: case RSX_UP16: {
        uint32_t v=asuint(b,part(b,x,0));
        for (unsigned i=0;i<4;i++) {
            if (n->op==RSX_UP4) {
                uint32_t c=def(b,195,b->t_int,2,def(b,196,b->t_int,2,def(b,124,b->t_int,1,v),cu(b,24-8*i)),cu(b,24));
                q[i]=fclamp(b,fdiv(b,def(b,111,b->t_float,1,c),cf(b,127)),-1,1);
            } else {
                int wide=n->op==RSX_UP16;
                uint32_t c=def(b,199,b->t_uint,2,def(b,194,b->t_uint,2,v,cu(b,wide?16*(i&1):8*i)),cu(b,wide?65535:255));
                c=fdiv(b,def(b,112,b->t_float,1,c),cf(b,wide?65535.f:255.f));
                if (n->op==RSX_UPG && i<3) c=pick(b,b->t_float,def(b,188,b->t_bool,2,c,cf(b,.04045f)),fdiv(b,c,cf(b,12.92f)),
                    ext(b,b->t_float,G_POW,2,fdiv(b,fadd(b,c,cf(b,.055f)),cf(b,1.055f)),cf(b,2.4f),0));
                q[i]=c;
            }
        }
        return make(b,q[0],q[1],q[2],q[3]);
    }
    default: b->error="operation without a SPIR-V form"; return zero;
    }
    #undef COMPARE
}
static uint32_t precision(B *b,uint32_t v,unsigned p) {
    switch (p) {
    case RSX_PREC_HALF: return def(b,116,b->t_v4,1,v);
    case RSX_PREC_FIXED12: return vclamp(b,v,-2,2);
    case RSX_PREC_FIXED9: return vclamp(b,v,-1,1);
    case RSX_PREC_SAT: return vclamp(b,v,0,1);
    default: return v;
    }
}
static uint32_t shape(B *b,uint32_t v,const RsxSrc *s,unsigned prec) { // swizzle, absolute, clamp, negate
    if (s->swizzle[0]!=0 || s->swizzle[1]!=1 || s->swizzle[2]!=2 || s->swizzle[3]!=3) v=def(b,79,b->t_v4,6,v,v,s->swizzle[0],s->swizzle[1],s->swizzle[2],s->swizzle[3]);
    if (prec==RSX_PREC_SAT) v=precision(b,v,prec);
    if (s->absolute) v=V1(b,G_FABS,v);
    if (prec && prec!=RSX_PREC_SAT) v=precision(b,v,prec);
    return s->negate?def(b,127,b->t_v4,1,v):v;
}
static uint32_t condition(B *b,const RsxInst *n) { // bvec4, or 0 when always true
    if (n->test==7) return 0;
    uint32_t v=load(b,b->t_v4,b->cc[n->test_reg]);
    v=def(b,79,b->t_v4,6,v,v,n->test_swizzle[0],n->test_swizzle[1],n->test_swizzle[2],n->test_swizzle[3]);
    static const uint8_t op[]={0,184,180,188,186,182,190}; // <, ==, <=, >, !=, >=
    if (!n->test) { uint32_t z=c4(b,0); return def(b,184,b->t_b4,2,z,z); }
    return def(b,op[n->test],b->t_b4,2,v,c4(b,0));
}
static uint32_t any(B *b,uint32_t test) {
    if (!test) { uint32_t z=cf(b,0); return def(b,180,b->t_bool,2,z,z); }
    return def(b,154,b->t_bool,1,test);
}
static uint32_t merge(B *b,uint32_t old,uint32_t v,unsigned mask,uint32_t test) {
    if (test) v=pick(b,b->t_v4,test,v,old);
    if (mask==15) return v;
    return def(b,79,b->t_v4,6,old,v,mask&1?4:0,mask&2?5:1,mask&4?6:2,mask&8?7:3);
}
static void masked(B *b,uint32_t ptr,uint32_t v,unsigned mask,uint32_t test) {
    if (!mask) return;
    store(b,ptr,mask==15 && !test?v:merge(b,load(b,b->t_v4,ptr),v,mask,test));
}
static uint32_t private4(B *b) { return global(b,59,b->p_private,2,6,global(b,46,b->t_v4,0)); }
static uint32_t variable(B *b,uint32_t pointer,unsigned storage) { return global(b,59,pointer,1,storage); }
static uint32_t inout(B *b,int out,unsigned location) {
    uint32_t v=variable(b,out?b->p_output:b->p_input,out?3:1);
    decorate(b,71,3,v,30,location);
    b->interface[b->interfaces++]=v;
    return v;
}
static uint32_t builtin(B *b,uint32_t type,unsigned storage,unsigned which) {
    uint32_t v=variable(b,global(b,32,0,2,storage,type),storage);
    decorate(b,71,3,v,11,which);
    b->interface[b->interfaces++]=v;
    return v;
}
static void common(B *b,const RsxProgram *p,const RsxShaderKey *key) {
    memset(b,0,sizeof *b);
    b->p=p; b->key=key; b->next=1; b->ext=b->next++;
    b->t_void=global(b,19,0,0); b->t_bool=global(b,20,0,0); b->t_float=global(b,22,0,1,32); b->t_int=global(b,21,0,2,32,1); b->t_uint=global(b,21,0,2,32,0);
    b->t_v2=global(b,23,0,2,b->t_float,2); b->t_v3=global(b,23,0,2,b->t_float,3); b->t_v4=global(b,23,0,2,b->t_float,4);
    b->t_b4=global(b,23,0,2,b->t_bool,4); b->t_u4=global(b,23,0,2,b->t_uint,4); b->t_i4=global(b,23,0,2,b->t_int,4);
    b->t_fn=global(b,33,0,1,b->t_void);
    b->p_private=global(b,32,0,2,6,b->t_v4); b->p_input=global(b,32,0,2,1,b->t_v4); b->p_output=global(b,32,0,2,3,b->t_v4);
    b->p_uniform4=global(b,32,0,2,2,b->t_v4); b->p_uniformu=global(b,32,0,2,2,b->t_uint);
    b->cc[0]=private4(b); b->cc[1]=private4(b);
}
static uint32_t array(B *b,uint32_t type,unsigned n,unsigned stride) {
    uint32_t t=global(b,28,0,2,type,cu(b,n));
    if (stride) decorate(b,71,3,t,6,stride);
    return t;
}
static void block(B *b,uint32_t type,unsigned members,const unsigned *offset,unsigned binding) {
    decorate(b,71,2,type,2);
    for (unsigned i=0;i<members;i++) decorate(b,72,4,type,i,35,offset[i]);
    b->ubo=variable(b,global(b,32,0,2,2,type),2);
    decorate(b,71,3,b->ubo,34,0); decorate(b,71,3,b->ubo,33,binding);
}
static void samplers(B *b,uint32_t mask,unsigned base) {
    for (unsigned i=0;i<16;i++) if (mask>>i&1) {
        unsigned d=b->key->dimension[i]==3?2:b->key->dimension[i]==4?3:1;
        if (!b->sampled[d]) b->sampled[d]=global(b,27,0,1,global(b,25,0,7,b->t_float,d,0,0,0,1,0));
        b->sampler[i]=variable(b,global(b,32,0,2,0,b->sampled[d]),0);
        decorate(b,71,3,b->sampler[i],34,0); decorate(b,71,3,b->sampler[i],33,base+i);
    }
}
static uint32_t coordinate(B *b,unsigned unit,uint32_t v,uint32_t scale) {
    unsigned d=b->key->dimension[unit];
    if (scale) v=vmul(b,v,scale);
    return d>=3?def(b,79,b->t_v3,5,v,v,0,1,2):def(b,79,b->t_v2,4,v,v,0,1);
}
static uint32_t *finish(B *b,uint32_t main,unsigned model,int depth,size_t *words,const char **error) {
    Words o={0};
    put(&o,0x07230203); put(&o,0x10000); put(&o,0); put(&o,b->next); put(&o,0);
    put(&o,0x20011); put(&o,1);
    put(&o,6u<<16|11); put(&o,b->ext); put(&o,0x4c534c47); put(&o,0x6474732e); put(&o,0x3035342e); put(&o,0); // GLSL.std.450
    put(&o,0x3000e); put(&o,0); put(&o,1);
    put(&o,(5+b->interfaces)<<16|15); put(&o,model); put(&o,main); put(&o,0x6e69616d); put(&o,0);
    for (unsigned i=0;i<b->interfaces;i++) put(&o,b->interface[i]);
    if (model==4) { put(&o,3u<<16|16); put(&o,main); put(&o,7); } // OriginUpperLeft
    if (depth) { put(&o,3u<<16|16); put(&o,main); put(&o,12); }
    const Words *part[]={&b->decorate,&b->global,&b->code};
    for (unsigned k=0;k<3;k++) { o.failed|=part[k]->failed; for (size_t i=0;i<part[k]->n;i++) put(&o,part[k]->w[i]); free(part[k]->w); }
    if (o.failed) b->error="out of memory";
    if (b->error) { *error=b->error; free(o.w); return NULL; }
    *words=o.n;
    return o.w;
}

// ---- Vertex programs
static uint32_t vertex_source(B *b,const RsxInst *n,const RsxSrc *s) {
    uint32_t v=c4(b,0);
    if (s->kind==RSX_SRC_TEMP) v=load(b,b->t_v4,b->temp[s->index]);
    else if (s->kind==RSX_SRC_INPUT) v=load(b,b->t_v4,b->input[s->index]);
    else if (s->kind==RSX_SRC_CONST) {
        if (s->relative) {
            uint32_t a=def(b,110,b->t_int,1,part(b,load(b,b->t_v4,b->address[n->address]),n->address_component));
            v=field(b,3,def(b,199,b->t_int,2,def(b,128,b->t_int,2,a,ci(b,s->index)),ci(b,511)),1);
        } else if (s->index<RSX_VP_CONSTANTS) v=field(b,3,ci(b,s->index),1);
    }
    return s->kind?shape(b,v,s,0):v;
}
static void vertex_group(B *b,const RsxInst *n,unsigned group) { // instructions that read before any writes
    uint32_t r[2]={0},test[2]={0};
    for (unsigned g=0;g<group;g++) {
        const RsxInst *q=n+g;
        uint32_t a[3];
        if (q->op==RSX_NOP || q->op>=RSX_KIL) continue;
        for (unsigned k=0;k<3;k++) a[k]=q->src[k].kind?vertex_source(b,q,q->src+k):c4(b,0);
        if (q->op==RSX_TXL) {
            uint32_t image=load(b,b->sampled[b->key->dimension[q->unit]==3?2:b->key->dimension[q->unit]==4?3:1],b->sampler[q->unit]);
            r[g]=def(b,88,b->t_v4,4,image,coordinate(b,q->unit,a[0],0),2,part(b,a[0],3));
        } else r[g]=compute(b,q,a);
        test[g]=condition(b,q);
    }
    for (unsigned g=0;g<group;g++) {
        const RsxInst *q=n+g;
        if (!r[g]) continue;
        uint32_t v=q->saturate?vclamp(b,r[g],0,1):r[g];
        if (q->op==RSX_ARL) { if (q->temp!=RSX_NO_REG) masked(b,b->address[q->temp],vclamp(b,v,-1e6f,1e6f),q->mask,test[g]); continue; }
        if (q->temp!=RSX_NO_REG) masked(b,b->temp[q->temp],v,q->mask,test[g]);
        if (q->output!=RSX_NO_REG) masked(b,b->output[q->output],v,q->mask,test[g]);
        if (q->set_cc) masked(b,b->cc[q->set_cc-1],v,q->mask,test[g]);
    }
}
static int flow(const RsxInst *n) { return n->op==RSX_BRA || n->op==RSX_CAL || n->op==RSX_RET; }
static void vertex_dispatch(B *b,unsigned entry) { // programs with branches: a switch over basic blocks inside a loop
    const RsxProgram *p=b->p;
    static uint8_t leader[2*RSX_VP_MAX+2];
    memset(leader,0,sizeof leader);
    leader[entry]=1;
    unsigned blocks=0;
    for (unsigned i=0;i<p->count;i++) {
        const RsxInst *n=p->inst+i;
        if (flow(n)) { leader[i+1]=1; if (n->op!=RSX_RET) leader[n->target]=1; }
        else if (n->end) leader[i+1]=1;
    }
    for (unsigned i=0;i<p->count;i++) if (leader[i] && !p->inst[i].paired) ++blocks; else if (p->inst[i].paired) leader[i]=0;
    uint32_t pi=global(b,32,0,2,6,b->t_int),pc=global(b,59,pi,2,6,ci(b,(int)entry)),depth=global(b,59,pi,2,6,ci(b,0)),steps=global(b,59,pi,2,6,ci(b,0));
    uint32_t t_stack=array(b,b->t_int,8,0),stack=global(b,59,global(b,32,0,2,6,t_stack),1,6);
    uint32_t head=label(b),test=label(b),body=label(b),next=label(b),done=label(b),join=label(b);
    static uint32_t at[2*RSX_VP_MAX+2];
    for (unsigned i=0;i<p->count;i++) at[i]=leader[i]?label(b):0;
    #define JUMP(value) do { store(b,pc,value); code(b,249,1,join); } while (0)
    code(b,249,1,head);
    begin(b,head); code(b,246,3,done,next,0); code(b,249,1,test);
    begin(b,test);
    uint32_t now=load(b,b->t_int,pc),count=load(b,b->t_int,steps);
    store(b,steps,def(b,128,b->t_int,2,count,ci(b,1)));
    uint32_t go=def(b,167,b->t_bool,2,def(b,177,b->t_bool,2,now,ci(b,(int)p->count)),def(b,177,b->t_bool,2,count,ci(b,65536)));
    code(b,250,3,go,body,done);
    begin(b,body);
    code(b,247,2,join,0);
    put(&b->code,(3+2*blocks)<<16|251); put(&b->code,now); put(&b->code,join);
    for (unsigned i=0;i<p->count;i++) if (at[i]) { put(&b->code,i); put(&b->code,at[i]); }
    for (unsigned i=0;i<p->count;) {
        if (!at[i]) { ++i; continue; } // unreachable
        begin(b,at[i]);
        for (;;) {
            unsigned group=i+1<p->count && p->inst[i+1].paired?2:1;
            const RsxInst *f=flow(p->inst+i+group-1)?p->inst+i+group-1:NULL;
            // The condition is read before the paired vector instruction writes.
            uint32_t taken=0;
            if (f) {
                if (f->boolean) {
                    uint32_t bits=load(b,b->t_uint,def(b,65,b->p_uniformu,2,b->ubo,ci(b,2)));
                    taken=def(b,f->when?171:170,b->t_bool,2,def(b,199,b->t_uint,2,bits,cu(b,1u<<(f->boolean-1))),cu(b,0));
                }
            }
            vertex_group(b,p->inst+i,group);
            int end=p->inst[i].end || p->inst[i+group-1].end;
            i+=group;
            if (f) {
                if (!taken) taken=any(b,condition(b,f));
                uint32_t other=ci(b,end?(int)p->count:(int)i);
                if (f->op==RSX_BRA) JUMP(pick(b,b->t_int,taken,ci(b,f->target),other));
                else if (f->op==RSX_CAL) {
                    uint32_t d=load(b,b->t_int,depth),slot=def(b,65,pi,2,stack,def(b,199,b->t_int,2,d,ci(b,7)));
                    store(b,slot,pick(b,b->t_int,taken,ci(b,(int)i),load(b,b->t_int,slot)));
                    store(b,depth,pick(b,b->t_int,taken,def(b,128,b->t_int,2,d,ci(b,1)),d));
                    JUMP(pick(b,b->t_int,taken,ci(b,f->target),other));
                } else {
                    uint32_t d=load(b,b->t_int,depth),up=def(b,130,b->t_int,2,d,ci(b,1)),slot=def(b,65,pi,2,stack,def(b,199,b->t_int,2,up,ci(b,7)));
                    uint32_t to=pick(b,b->t_int,def(b,173,b->t_bool,2,d,ci(b,0)),load(b,b->t_int,slot),ci(b,(int)p->count));
                    store(b,depth,pick(b,b->t_int,taken,up,d));
                    JUMP(pick(b,b->t_int,taken,to,other));
                }
                break;
            }
            if (end) { JUMP(ci(b,(int)p->count)); break; }
            if (i>=p->count || at[i]) { JUMP(ci(b,(int)i)); break; }
        }
    }
    begin(b,join); code(b,249,1,next);
    begin(b,next); code(b,249,1,head);
    begin(b,done);
    #undef JUMP
}
uint32_t *rsx_spirv_vertex(const RsxProgram *p,const RsxShaderKey *key,size_t *words,const char **error) {
    static B state;
    B *b=&state;
    common(b,p,key);
    b->vertex=1;
    int vk=key->flags&RSX_FLAG_VULKAN;
    uint32_t t_const=array(b,b->t_v4,512,16),t_block=global(b,30,0,4,b->t_v4,b->t_v4,b->t_uint,t_const);
    static const unsigned offset[]={0,16,32,48};
    block(b,t_block,4,offset,vk?RSX_VK_VERTEX_UBO:0);
    samplers(b,p->textures,vk?RSX_VK_VERTEX_TEXTURE:0);
    for (unsigned i=0;i<16;i++) if (p->inputs>>i&1) b->input[i]=inout(b,0,i);
    for (unsigned i=0;i<p->count;i++) {
        const RsxInst *n=p->inst+i;
        if (n->op!=RSX_ARL && n->temp!=RSX_NO_REG && !b->temp[n->temp]) b->temp[n->temp]=private4(b);
        for (unsigned k=0;k<3;k++) if (n->src[k].kind==RSX_SRC_TEMP && !b->temp[n->src[k].index]) b->temp[n->src[k].index]=private4(b);
    }
    b->address[0]=private4(b); b->address[1]=private4(b);
    uint32_t zero=cf(b,0),start=global(b,44,b->t_v4,4,zero,zero,zero,cf(b,1));
    for (unsigned i=0;i<16;i++) b->output[i]=global(b,59,b->p_private,2,6,start);
    uint32_t position=builtin(b,b->t_v4,3,0),size=key->flags&RSX_FLAG_POINT?builtin(b,b->t_float,3,1):0,to[15];
    for (unsigned i=0;i<15;i++) { to[i]=inout(b,1,i); if (i<4 && key->flags&RSX_FLAG_FLAT) decorate(b,71,2,to[i],14); }
    uint32_t main=b->next++;
    put(&b->code,5u<<16|54); put(&b->code,b->t_void); put(&b->code,main); put(&b->code,0); put(&b->code,b->t_fn);
    begin(b,label(b));
    unsigned entry=p->start[p->literals];
    if (p->branches) vertex_dispatch(b,entry);
    else for (unsigned i=entry;i<p->count;) {
        unsigned group=i+1<p->count && p->inst[i+1].paired?2:1;
        vertex_group(b,p->inst+i,group);
        int end=p->inst[i].end || p->inst[i+group-1].end;
        i+=group;
        if (end) break;
    }
    // Window transform folded into clip space
    uint32_t h=load(b,b->t_v4,b->output[0]),w=part(b,h,3),scale=field(b,0,0,0),off=field(b,1,0,0),q[3];
    for (unsigned i=0;i<3;i++) q[i]=fadd(b,fmul(b,part(b,h,i),part(b,scale,i)),fmul(b,w,part(b,off,i)));
    store(b,position,make(b,q[0],q[1],q[2],w));
    if (size) {
        uint32_t own=part(b,load(b,b->t_v4,b->output[6]),0),fixed=part(b,off,3);
        store(b,size,p->outputs>>6&1?fmul(b,pick(b,b->t_float,greater(b,own,0),own,fixed),part(b,scale,3)):fmul(b,fixed,part(b,scale,3)));
    }
    static const uint8_t from[]={1,2,3,4,5,7,8,9,10,11,12,13,14,15,6};
    for (unsigned i=0;i<15;i++) store(b,to[i],load(b,b->t_v4,b->output[from[i]]));
    code(b,253,0); code(b,56,0);
    return finish(b,main,0,0,words,error);
}

// ---- Fragment programs
static uint32_t read_register(B *b,unsigned index,int half) {
    unsigned r=half?index/2:index;
    if (half && index>=96) return c4(b,0);
    if (!half && index>=48) return c4(b,0);
    if (b->full_used[r] && b->half_used[r]) { // both views in use: raw storage
        uint32_t v=load(b,b->t_u4,b->temp[r]);
        if (!half) return def(b,124,b->t_v4,1,v);
        uint32_t lo=ext(b,b->t_v2,G_UNPACKHALF,1,def(b,81,b->t_uint,2,v,(index&1)*2),0,0),hi=ext(b,b->t_v2,G_UNPACKHALF,1,def(b,81,b->t_uint,2,v,(index&1)*2+1),0,0);
        return def(b,79,b->t_v4,6,lo,hi,0,1,2,3);
    }
    if (half) return b->half[index]?load(b,b->t_v4,b->half[index]):c4(b,0);
    return b->temp[r]?load(b,b->t_v4,b->temp[r]):c4(b,0);
}
static void write_register(B *b,const RsxInst *n,uint32_t v,uint32_t test) {
    unsigned r=n->half?n->temp/2:n->temp;
    if (b->full_used[r] && b->half_used[r]) {
        v=n->mask==15 && !test?v:merge(b,read_register(b,n->temp,n->half),v,n->mask,test);
        if (!n->half) { store(b,b->temp[r],def(b,124,b->t_u4,1,v)); return; }
        uint32_t raw=load(b,b->t_u4,b->temp[r]);
        for (unsigned i=0;i<2;i++) raw=def(b,82,b->t_u4,3,ext(b,b->t_uint,G_PACKHALF,1,def(b,79,b->t_v2,4,v,v,2*i,2*i+1),0,0),raw,(n->temp&1)*2+i);
        store(b,b->temp[r],raw);
        return;
    }
    if (n->half) v=def(b,116,b->t_v4,1,v);
    masked(b,n->half?b->half[n->temp]:b->temp[r],v,n->mask,test);
}
static uint32_t fragment_input(B *b,const RsxSrc *s) {
    unsigned index=s->index;
    uint32_t v;
    if (s->relative) {
        uint32_t at=def(b,128,b->t_int,2,b->counter?load(b,b->t_int,b->counter):ci(b,0),ci(b,s->index));
        v=load(b,b->t_v4,def(b,65,b->p_private,2,b->texarray,def(b,139,b->t_int,2,at,ci(b,10))));
        index=4;
    } else v=load(b,b->t_v4,b->input[index]);
    if (index==1 || index==2) v=vclamp(b,v,0,1);
    if (s->perspective && index>=4 && index<=13) v=vmul(b,v,splat(b,part(b,load(b,b->t_v4,b->frag_coord),3)));
    return v;
}
static int keeps(unsigned op) { return op==RSX_NRM || op==RSX_MAX || op==RSX_MIN || op==RSX_COS || op==RSX_SIN || op==RSX_REFL || op==RSX_FRC || op==RSX_LIT || op==RSX_LIF || op==RSX_LG2; }
static void fragment_instruction(B *b,const RsxInst *n) {
    uint32_t a[3],out;
    if (n->op==RSX_KIL) {
        uint32_t k=any(b,condition(b,n));
        store(b,b->killed,def(b,166,b->t_bool,2,load(b,b->t_bool,b->killed),k));
        return;
    }
    if (n->temp==RSX_NO_REG && !n->set_cc) return;
    for (unsigned k=0;k<3;k++) {
        const RsxSrc *s=n->src+k;
        unsigned prec=s->precision;
        if (!s->kind) { a[k]=c4(b,0); continue; }
        if (s->kind==RSX_SRC_TEMP) { a[k]=read_register(b,s->index,s->half); if (s->half && prec==RSX_PREC_HALF) prec=0; }
        else if (s->kind==RSX_SRC_CONST) a[k]=field(b,3,ci(b,s->index),1);
        else { a[k]=fragment_input(b,s); if (!s->relative && (s->index==1 || s->index==2)) prec=0; }
        a[k]=shape(b,a[k],s,prec);
    }
    uint32_t test=condition(b,n);
    if (n->op>=RSX_TEX && n->op<=RSX_TXL) {
        uint32_t c=a[0],scale=field(b,2,ci(b,n->unit),1);
        if (n->op==RSX_TXP) c=def(b,136,b->t_v4,2,c,splat(b,part(b,c,3)));
        uint32_t image=load(b,b->sampled[b->key->dimension[n->unit]==3?2:b->key->dimension[n->unit]==4?3:1],b->sampler[n->unit]);
        c=coordinate(b,n->unit,c,scale);
        if (n->op==RSX_TXB) out=def(b,87,b->t_v4,4,image,c,1,part(b,a[1],0));
        else if (n->op==RSX_TXL) out=def(b,88,b->t_v4,4,image,c,2,part(b,a[1],0));
        else if (n->op==RSX_TXD) out=def(b,88,b->t_v4,5,image,c,4,coordinate(b,n->unit,a[1],scale),coordinate(b,n->unit,a[2],scale));
        else out=def(b,87,b->t_v4,2,image,c);
        if (n->expand) out=vsub(b,vmul(b,out,c4(b,2)),c4(b,1));
    } else if (n->op==RSX_DDX || n->op==RSX_DDY) out=def(b,n->op==RSX_DDX?207:208,b->t_v4,1,a[0]);
    else out=compute(b,n,a);
    if (n->scale) out=vmul(b,out,c4(b,n->scale<4?(float)(1<<n->scale):1.f/(float)(1<<(n->scale-4))));
    unsigned prec=n->precision?n->precision:n->half?RSX_PREC_HALF:0;
    if (n->saturate) out=vclamp(b,out,0,1);
    else if (prec && !keeps(n->op) && !(n->half && prec==RSX_PREC_HALF && n->temp!=RSX_NO_REG && !n->set_cc)) out=precision(b,out,prec);
    if (n->temp!=RSX_NO_REG) write_register(b,n,out,test);
    if (n->set_cc) masked(b,b->cc[n->set_cc-1],out,n->mask,test);
}
static void fragment_body(B *b) {
    const RsxProgram *p=b->p;
    struct { unsigned entry; uint32_t merge,other,next,left,saved; int loop; } open[17];
    unsigned depth=0;
    uint32_t pi=global(b,32,0,2,6,b->t_int);

    for (unsigned pc=0;;pc++) {
        while (depth) {
            unsigned d=depth-1;
            const RsxInst *o=p->inst+open[d].entry;
            if (!open[d].loop && open[d].other && pc==o->target && o->target!=o->done) {
                code(b,249,1,open[d].merge);
                begin(b,open[d].other); open[d].other=0;
            }
            if (pc!=o->done) break;
            code(b,249,1,open[d].loop?open[d].next:open[d].merge);
            if (open[d].loop) {
                begin(b,open[d].next);
                store(b,open[d].left,def(b,130,b->t_int,2,load(b,b->t_int,open[d].left),ci(b,1)));
                store(b,b->counter,def(b,128,b->t_int,2,load(b,b->t_int,b->counter),ci(b,(int8_t)o->step)));
                code(b,249,1,open[d].saved);
            } else if (open[d].other) { begin(b,open[d].other); code(b,249,1,open[d].merge); }
            begin(b,open[d].merge);
            --depth;
        }
        if (pc>=p->count) break;
        const RsxInst *n=p->inst+pc;
        switch (n->op) {
        case RSX_IF:
            open[depth].entry=pc; open[depth].loop=0; open[depth].merge=label(b); open[depth].other=label(b);
            { uint32_t yes=label(b),c=any(b,condition(b,n)); code(b,247,2,open[depth].merge,0); code(b,250,3,c,yes,open[depth].other); begin(b,yes); }
            ++depth;
            break;
        case RSX_LOOP: {
            if (depth) for (unsigned d=0;d<depth;d++) if (open[d].loop && b->p->relative) { b->error="nested loops with indexed inputs"; return; }
            uint32_t head=label(b),test=label(b),body=label(b),c=any(b,condition(b,n));
            open[depth].entry=pc; open[depth].loop=1; open[depth].merge=label(b); open[depth].next=label(b); open[depth].other=0; open[depth].saved=head;
            open[depth].left=global(b,59,pi,1,6);
            store(b,open[depth].left,pick(b,b->t_int,c,ci(b,n->count),ci(b,0)));
            store(b,b->counter,ci(b,n->first));
            code(b,249,1,head);
            begin(b,head); code(b,246,3,open[depth].merge,open[depth].next,0); code(b,249,1,test);
            begin(b,test); code(b,250,3,def(b,173,b->t_bool,2,load(b,b->t_int,open[depth].left),ci(b,0)),body,open[depth].merge);
            begin(b,body);
            ++depth;
            break;
        }
        case RSX_BRK: case RSX_RET: {
            uint32_t to=0;
            if (n->op==RSX_BRK) { for (unsigned d=depth;d-->0;) if (open[d].loop) { to=open[d].merge; break; } }
            uint32_t yes=label(b),no=label(b),c=any(b,condition(b,n));
            code(b,247,2,no,0); code(b,250,3,c,yes,no);
            begin(b,yes); if (to) code(b,249,1,to); else code(b,253,0);
            begin(b,no);
            break;
        }
        case RSX_NOP: break;
        default: fragment_instruction(b,n);
        }
        if (n->end && !depth) break;
    }
    code(b,253,0);
}
uint32_t *rsx_spirv_fragment(const RsxProgram *p,const RsxShaderKey *key,size_t *words,const char **error) {
    static B state;
    B *b=&state;
    common(b,p,key);
    int vk=key->flags&RSX_FLAG_VULKAN;
    uint32_t t_scale=array(b,b->t_v4,16,16),t_literal=array(b,b->t_v4,RSX_FP_MAX,16),t_block=global(b,30,0,4,b->t_v4,b->t_v4,t_scale,t_literal);
    static const unsigned offset[]={0,16,32,288};
    block(b,t_block,4,offset,vk?RSX_VK_FRAGMENT_UBO:0);
    samplers(b,p->textures,vk?RSX_VK_FRAGMENT_TEXTURE:0);
    int wide=key->flags&RSX_FLAG_WIDE;
    static const uint8_t full[]={0,2,3,4},half[]={0,4,6,8};
    // Which view of each register pair is used?
    for (unsigned i=0;i<p->count;i++) {
        const RsxInst *n=p->inst+i;
        if (n->temp!=RSX_NO_REG) { if (n->half) b->half_used[n->temp/2]=1; else b->full_used[n->temp]=1; }
        for (unsigned k=0;k<3;k++) if (n->src[k].kind==RSX_SRC_TEMP) { if (!n->src[k].half) b->full_used[n->src[k].index]=1; else if (n->src[k].index<96) b->half_used[n->src[k].index/2]=1; }
    }
    if (wide) for (unsigned i=0;i<4;i++) b->full_used[full[i]]=1; else for (unsigned i=0;i<4;i++) b->half_used[half[i]/2]=1;
    if (key->flags&RSX_FLAG_DEPTH) b->full_used[1]=1;
    uint32_t p_raw=0;
    for (unsigned i=0;i<48;i++) {
        if (b->full_used[i] && b->half_used[i]) {
            if (!p_raw) p_raw=global(b,32,0,2,6,b->t_u4);
            b->temp[i]=global(b,59,p_raw,2,6,global(b,46,b->t_u4,0));
        } else if (b->full_used[i]) b->temp[i]=private4(b);
        else if (b->half_used[i]) { b->half[2*i]=private4(b); b->half[2*i+1]=private4(b); }
    }
    uint32_t pb=global(b,32,0,2,6,b->t_bool);
    b->killed=global(b,59,pb,2,6,global(b,42,b->t_bool,0));
    b->counter=global(b,59,global(b,32,0,2,6,b->t_int),2,6,ci(b,0));
    b->frag_coord=builtin(b,b->t_v4,1,15);
    uint32_t in[15]={0};
    int back=key->flags&RSX_FLAG_TWO_SIDE;
    if (back || p->inputs>>14&1) b->front=builtin(b,b->t_bool,1,17);
    for (unsigned i=0;i<15;i++) {
        int need=i<2?p->inputs>>(1+i)&1:i<4?back && p->inputs>>(i-1)&1:p->inputs>>(i-1)&1;
        if (!need) continue;
        in[i]=inout(b,0,i);
        if (i<4 && key->flags&RSX_FLAG_FLAT) decorate(b,71,2,in[i],14);
    }
    for (unsigned i=0;i<15;i++) if (p->inputs>>i&1) b->input[i]=private4(b);
    if (p->relative) b->texarray=global(b,59,global(b,32,0,2,6,array(b,b->t_v4,10,0)),1,6);
    uint32_t color[4]={0},depth=0;
    for (unsigned i=0;i<4;i++) if (key->targets>>i&1) color[i]=inout(b,1,i);
    if (key->flags&RSX_FLAG_DEPTH) depth=builtin(b,b->t_float,3,22);
    uint32_t body=b->next++,main=b->next++;
    put(&b->code,5u<<16|54); put(&b->code,b->t_void); put(&b->code,main); put(&b->code,0); put(&b->code,b->t_fn);
    begin(b,label(b));
    uint32_t misc=field(b,0,0,0),coord=load(b,b->t_v4,b->frag_coord),f1=cf(b,1);
    if (p->inputs&1) {
        uint32_t x=fmul(b,part(b,coord,0),part(b,misc,2)),y=fmul(b,part(b,coord,1),part(b,misc,3));
        if (key->flags&RSX_FLAG_WPOS_FLIP) y=fsub(b,part(b,misc,1),y);
        store(b,b->input[0],make(b,x,y,part(b,coord,2),part(b,coord,3)));
    }
    uint32_t face=b->front?load(b,b->t_bool,b->front):0;
    for (unsigned k=0;k<2;k++) if (p->inputs>>(1+k)&1) {
        uint32_t v=load(b,b->t_v4,in[k]);
        if (back) v=pick(b,b->t_v4,def(b,80,b->t_b4,4,face,face,face,face),v,load(b,b->t_v4,in[2+k]));
        store(b,b->input[1+k],v);
    }
    if (p->inputs>>3&1) {
        uint32_t f=part(b,load(b,b->t_v4,in[4]),0),k=field(b,1,0,0),p0=part(b,k,0),p1=part(b,k,1),q=cf(b,0);
        unsigned m=key->fog; // 1 linear, 2 exp, 3 exp2, +4 absolute
        if (m&3) {
            q=fmul(b,p1,m&4?F1(b,G_FABS,f):f);
            q=fadd(b,q,fsub(b,p0,cf(b,(m&3)==1?1:1.5f)));
            if ((m&3)==2) q=F1(b,G_EXP2,fmul(b,q,cf(b,16)));
            if ((m&3)==3) q=F1(b,G_EXP2,fmul(b,fmul(b,q,q),cf(b,-32)));
        }
        store(b,b->input[3],make(b,f,fclamp(b,q,0,1),cf(b,0),cf(b,0)));
    }
    for (unsigned k=0;k<10;k++) if (p->inputs>>(4+k)&1) {
        uint32_t v=load(b,b->t_v4,in[5+k]);
        if (key->coord2>>k&1) v=make(b,part(b,v,0),part(b,v,1),cf(b,0),part(b,coord,3));
        store(b,b->input[4+k],v);
        if (b->texarray) store(b,def(b,65,b->p_private,2,b->texarray,ci(b,(int)k)),v);
    }
    if (p->inputs>>14&1) store(b,b->input[14],splat(b,pick(b,b->t_float,face,f1,cf(b,-1))));
    def(b,57,b->t_void,1,body);
    uint32_t dead=load(b,b->t_bool,b->killed),first=read_register(b,0,!wide);
    if (key->alpha!=7) { // compared at eight bits, like the reference
        uint32_t v=F1(b,G_FLOOR,fadd(b,fmul(b,fclamp(b,part(b,first,3),0,1),cf(b,255)),cf(b,.5f)));
        static const uint8_t fail[]={0,190,183,186,188,180,184}; // complement of <, ==, <=, >, !=, >=
        uint32_t lost=key->alpha?def(b,fail[key->alpha],b->t_bool,2,v,part(b,misc,0)):def(b,180,b->t_bool,2,f1,f1);
        dead=def(b,166,b->t_bool,2,dead,lost);
    }
    uint32_t kill=label(b),live=label(b);
    if (p->kills || key->alpha!=7) { code(b,247,2,live,0); code(b,250,3,dead,kill,live); begin(b,kill); code(b,252,0); begin(b,live); }
    if (depth) store(b,depth,fclamp(b,part(b,read_register(b,1,0),2),0,1));
    for (unsigned i=0;i<4;i++) if (color[i]) { unsigned o=key->targets==2?0:i; store(b,color[i],o?read_register(b,wide?full[o]:half[o],!wide):first); }
    code(b,253,0); code(b,56,0);
    put(&b->code,5u<<16|54); put(&b->code,b->t_void); put(&b->code,body); put(&b->code,0); put(&b->code,b->t_fn);
    begin(b,label(b));
    fragment_body(b);
    code(b,56,0);
    return finish(b,main,4,depth!=0,words,error);
}
