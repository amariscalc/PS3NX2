// SPDX-License-Identifier: MIT
// Microcode decoding and the reference interpreter. Field layouts and corner
// cases follow RPCS3's program decompilers.
#include "rsx_shader.h"
#include <math.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O3") // the reference rasterizer spends its time here
#endif

static const char *const names[RSX_OPS]={"NOP","MOV","MUL","ADD","MAD","DP2","DP2A","DP3","DP4","DPH","DST","MIN","MAX","SLT","SGE","SLE","SGT","SNE","SEQ","SFL","STR","SSG","ARL","FRC","FLR",
    "RCP","RCC","RSQ","EXP","LOG","EX2","LG2","LIT","LIF","SIN","COS","LRP","POW","DIV","DIVSQ","NRM","REFL","DDX","DDY","TEX","TXP","TXD","TXB","TXL","BEM",
    "PK2","UP2","PK4","UP4","PKB","UPB","PK16","UP16","PKG","UPG","KIL","BRA","CAL","RET","IF","LOOP","BRK"};
const char *rsx_op_name(unsigned op) { return op<RSX_OPS?names[op]:"?"; }
static uint64_t hash_words(const uint32_t *w,unsigned n) {
    uint64_t h=UINT64_C(14695981039346656037);
    for (unsigned i=0;i<n;i++) h=(h^w[i])*UINT64_C(1099511628211);
    return h^h>>29;
}
static int fail(RsxProgram *p,const char *why,const uint32_t *w,unsigned at) {
    p->error=why; p->error_at=at;
    memcpy(p->error_word,w,16);
    return 0;
}

// Vertex programs: each slot issues one vector and one scalar operation.
static int vertex_source(uint32_t bits,unsigned input,unsigned constant,int relative,int absolute,RsxSrc *s) {
    memset(s,0,sizeof *s);
    s->kind=bits&3;
    s->index=(uint16_t)(s->kind==RSX_SRC_TEMP?(bits>>2)&63:s->kind==RSX_SRC_INPUT?input:constant);
    for (unsigned i=0;i<4;i++) s->swizzle[i]=(bits>>(14-2*i))&3;
    s->negate=(bits>>16)&1;
    s->absolute=absolute!=0;
    s->relative=s->kind==RSX_SRC_CONST && relative;
    return s->kind!=0 && !(s->kind==RSX_SRC_TEMP && s->index>=48);
}
int rsx_decode_vertex(RsxProgram *p,const uint32_t *words,unsigned count,unsigned start) {
    static const uint8_t vec[]={RSX_NOP,RSX_MOV,RSX_MUL,RSX_ADD,RSX_MAD,RSX_DP3,RSX_DPH,RSX_DP4,RSX_DST,RSX_MIN,RSX_MAX,RSX_SLT,RSX_SGE,RSX_ARL,RSX_FRC,RSX_FLR,
        RSX_SEQ,RSX_SFL,RSX_SGT,RSX_SLE,RSX_SNE,RSX_STR,RSX_SSG,RSX_OPS,RSX_OPS,RSX_TXL};
    static const uint8_t sca[]={RSX_NOP,RSX_MOV,RSX_RCP,RSX_RCC,RSX_RSQ,RSX_EXP,RSX_LOG,RSX_LIT,RSX_BRA,RSX_BRA,RSX_CAL,RSX_CAL,RSX_RET,RSX_LG2,RSX_EX2,RSX_SIN,RSX_COS,RSX_BRA,RSX_CAL};
    static const uint8_t used[RSX_OPS]={[RSX_MOV]=1,[RSX_MUL]=3,[RSX_ADD]=5,[RSX_MAD]=7,[RSX_DP3]=3,[RSX_DPH]=3,[RSX_DP4]=3,[RSX_DST]=3,[RSX_MIN]=3,[RSX_MAX]=3,[RSX_SLT]=3,[RSX_SGE]=3,
        [RSX_ARL]=1,[RSX_FRC]=1,[RSX_FLR]=1,[RSX_SEQ]=3,[RSX_SGT]=3,[RSX_SLE]=3,[RSX_SNE]=3,[RSX_SSG]=1,[RSX_TXL]=1};
    memset(p,0,offsetof(RsxProgram,inst));
    p->literals=0; p->inputs=p->outputs=p->textures=p->bytes=0; p->branches=p->kills=p->relative=0; p->error=NULL;
    if (count>RSX_VP_MAX*4) count=RSX_VP_MAX*4;
    // Follow control flow from the entry to find the last slot that matters.
    unsigned last=start,limit=count/4;
    if (start>=limit) { static const uint32_t none[4]; return fail(p,"vertex program start outside the loaded program",none,start); }
    for (unsigned at=start;at<limit;at++) {
        const uint32_t *w=words+4*at;
        unsigned s=w[1]>>27,to=(w[0]>>23&1)<<9|(w[2]&63)<<3|w[3]>>29;
        if ((s>=8 && s<=11) || s==17 || s==18) { if (to>=limit) return fail(p,"vertex branch target outside the program",w,at); if (to>last) last=to; }
        if (at>last) last=at;
        if (w[3]&1 && at>=last) break;
    }
    if (last>=limit) last=limit-1;
    for (unsigned at=0;at<=last;at++) {
        const uint32_t *w=words+4*at;
        p->start[at]=(uint16_t)p->count;
        unsigned v=(w[1]>>22)&31,s=w[1]>>27,cond=(w[0]>>10)&7;
        uint32_t bits[3]={(w[1]&255)<<9|w[2]>>23,(w[2]>>6)&0x1ffff,(w[2]&63)<<11|w[3]>>21};
        if (v>=sizeof vec || vec[v]==RSX_OPS) return fail(p,"unknown vertex vector opcode",w,at);
        if (s>=sizeof sca) return fail(p,"unsupported vertex scalar opcode (PSH, POP or invalid)",w,at);
        RsxInst base={.saturate=(w[0]>>26)&1,.test=(w[0]>>13)&1?(uint8_t)cond:cond?7:0,.test_reg=(w[0]>>25)&1,.temp=RSX_NO_REG,.output=RSX_NO_REG,
            .address=(w[0]>>24)&1,.address_component=w[0]&3};
        for (unsigned i=0;i<4;i++) base.test_swizzle[i]=(w[0]>>(8-2*i))&3;
        unsigned output=(w[3]>>2)&31,vtemp=(w[0]>>15)&63,stemp=(w[3]>>7)&63,cc=(w[0]>>14&1)|(w[0]>>29&1);
        int vector_result=(w[0]>>30)&1,relative=(w[3]>>1)&1;
        if (output!=31 && output>15) return fail(p,"vertex output register out of range",w,at);
        int emitted=0;
        if (vec[v]!=RSX_NOP) {
            RsxInst i=base;
            i.op=vec[v];
            i.mask=(w[3]>>13)&15;
            i.mask=(uint8_t)((i.mask&8)>>3|(i.mask&4)>>1|(i.mask&2)<<1|(i.mask&1)<<3); // x is bit zero
            for (unsigned k=0;k<3;k++) if (used[i.op]>>k&1 && !vertex_source(bits[k],(w[1]>>8)&15,(w[1]>>12)&1023,relative,w[0]>>(21+k)&1,i.src+k))
                return fail(p,"vertex source register",w,at);
            if (i.op==RSX_ADD) { i.src[1]=i.src[2]; memset(i.src+2,0,sizeof i.src[2]); } // the adder reads the third port
            if (vtemp!=63) i.temp=(uint8_t)vtemp;
            if (vector_result && output!=31) i.output=(uint8_t)output;
            if (cc && i.temp==RSX_NO_REG && i.output==RSX_NO_REG) i.set_cc=(uint8_t)(1+base.test_reg);
            if (i.op==RSX_ARL && i.temp!=RSX_NO_REG) i.temp&=1;
            else if (i.temp!=RSX_NO_REG && i.temp>=48) return fail(p,"vertex temporary register out of range",w,at);
            if (i.op==RSX_TXL) { i.unit=(w[2]>>8)&3; p->textures|=1u<<i.unit; }
            p->inst[p->count++]=i;
            emitted=1;
        }
        if (sca[s]!=RSX_NOP) {
            RsxInst i=base;
            i.op=sca[s];
            i.mask=(w[3]>>17)&15;
            i.mask=(uint8_t)((i.mask&8)>>3|(i.mask&4)>>1|(i.mask&2)<<1|(i.mask&1)<<3);
            i.paired=(uint8_t)emitted;
            int flow=i.op==RSX_BRA || i.op==RSX_CAL || i.op==RSX_RET;
            if (!flow) {
                if (!vertex_source(bits[2],(w[1]>>8)&15,(w[1]>>12)&1023,relative,w[0]>>23&1,i.src)) return fail(p,"vertex source register",w,at);
                if (stemp!=63) i.temp=(uint8_t)stemp;
                if (!vector_result && output!=31) i.output=(uint8_t)output;
                if (cc && i.temp==RSX_NO_REG && i.output==RSX_NO_REG) i.set_cc=(uint8_t)(1+base.test_reg);
                if (i.temp!=RSX_NO_REG && i.temp>=48) return fail(p,"vertex temporary register out of range",w,at);
            } else {
                p->branches=1;
                i.target=(uint16_t)((w[0]>>23&1)<<9|(w[2]&63)<<3|w[3]>>29); // slot, resolved below
                if (s==8) { i.src[0].relative=1; return fail(p,"indirect vertex branch (BRA)",w,at); }
                if (s==17 || s==18) { i.boolean=(uint8_t)(1+((w[3]>>23)&31)); i.when=(w[3]>>28)&1; i.test=7; }
            }
            p->inst[p->count++]=i;
            emitted=1;
        }
        if (!emitted) p->inst[p->count++]=(RsxInst){.op=RSX_NOP,.temp=RSX_NO_REG,.output=RSX_NO_REG};
        RsxInst *l=p->inst+p->count-1;
        l->end=w[3]&1;
    }
    p->start[last+1]=(uint16_t)p->count;
    for (unsigned i=0;i<p->count;i++) {
        RsxInst *n=p->inst+i;
        if (n->op==RSX_BRA || n->op==RSX_CAL) n->target=p->start[n->target];
        for (unsigned k=0;k<3;k++) {
            if (n->src[k].kind==RSX_SRC_INPUT) p->inputs|=1u<<n->src[k].index;
            p->relative|=n->src[k].relative;
        }
        if (n->output!=RSX_NO_REG) p->outputs|=1u<<n->output;
    }
    p->bytes=16*(last+1);
    p->hash=p->code_hash=hash_words(words,4*(last+1))^start*UINT64_C(0x9e3779b97f4a7c15);
    p->literals=start; // entry slot of a vertex program
    return 1;
}

// Fragment programs keep constants inline after the instruction that reads them.
static uint32_t halves(uint32_t v) { return v<<16|v>>16; }
int rsx_decode_fragment(RsxProgram *p,const uint32_t *words,unsigned count) {
    static const uint8_t ops[128]={[0]=RSX_NOP,[1]=RSX_MOV,[2]=RSX_MUL,[3]=RSX_ADD,[4]=RSX_MAD,[5]=RSX_DP3,[6]=RSX_DP4,[7]=RSX_DST,[8]=RSX_MIN,[9]=RSX_MAX,[10]=RSX_SLT,[11]=RSX_SGE,
        [12]=RSX_SLE,[13]=RSX_SGT,[14]=RSX_SNE,[15]=RSX_SEQ,[16]=RSX_FRC,[17]=RSX_FLR,[18]=RSX_KIL,[19]=RSX_PK4,[20]=RSX_UP4,[21]=RSX_DDX,[22]=RSX_DDY,[23]=RSX_TEX,[24]=RSX_TXP,
        [25]=RSX_TXD,[26]=RSX_RCP,[27]=RSX_RSQ,[28]=RSX_EX2,[29]=RSX_LG2,[30]=RSX_LIT,[31]=RSX_LRP,[32]=RSX_STR,[33]=RSX_SFL,[34]=RSX_COS,[35]=RSX_SIN,[36]=RSX_PK2,[37]=RSX_UP2,
        [38]=RSX_POW,[39]=RSX_PKB,[40]=RSX_UPB,[41]=RSX_PK16,[42]=RSX_UP16,[43]=RSX_BEM,[44]=RSX_PKG,[45]=RSX_UPG,[46]=RSX_DP2A,[47]=RSX_TXL,[49]=RSX_TXB,
        [54]=RSX_REFL,[56]=RSX_DP2,[57]=RSX_NRM,[58]=RSX_DIV,[59]=RSX_DIVSQ,[60]=RSX_LIF,[61]=RSX_NOP,[62]=RSX_NOP};
    static const uint8_t sources[RSX_OPS]={[RSX_MOV]=1,[RSX_MUL]=2,[RSX_ADD]=2,[RSX_MAD]=3,[RSX_DP3]=2,[RSX_DP4]=2,[RSX_DST]=2,[RSX_MIN]=2,[RSX_MAX]=2,[RSX_SLT]=2,[RSX_SGE]=2,[RSX_SLE]=2,
        [RSX_SGT]=2,[RSX_SNE]=2,[RSX_SEQ]=2,[RSX_FRC]=1,[RSX_FLR]=1,[RSX_PK4]=1,[RSX_UP4]=1,[RSX_DDX]=1,[RSX_DDY]=1,[RSX_TEX]=1,[RSX_TXP]=1,[RSX_TXD]=3,[RSX_RCP]=1,[RSX_RSQ]=1,
        [RSX_EX2]=1,[RSX_LG2]=1,[RSX_LIT]=1,[RSX_LRP]=3,[RSX_COS]=1,[RSX_SIN]=1,[RSX_PK2]=1,[RSX_UP2]=1,[RSX_POW]=2,[RSX_PKB]=1,[RSX_UPB]=1,[RSX_PK16]=1,[RSX_UP16]=1,[RSX_BEM]=3,
        [RSX_PKG]=1,[RSX_UPG]=1,[RSX_DP2A]=3,[RSX_TXL]=2,[RSX_TXB]=2,[RSX_REFL]=2,[RSX_DP2]=2,[RSX_NRM]=1,[RSX_DIV]=2,[RSX_DIVSQ]=2,[RSX_LIF]=1};
    memset(p,0,offsetof(RsxProgram,inst));
    p->fragment=1; p->literals=0; p->code_hash=UINT64_C(14695981039346656037); p->inputs=p->outputs=p->textures=p->bytes=0; p->branches=p->kills=p->relative=0; p->error=NULL;
    static uint16_t at_word[RSX_FP_MAX*8]; // word offset to instruction, for structured targets
    unsigned pos=0;
    memset(at_word,0xff,sizeof at_word);
    struct { uint16_t inst; uint32_t other,end; } open[16];
    unsigned depth=0;
    for (;;) {
        uint32_t w[4];
        if (pos+4>count) { memset(w,0,sizeof w); return fail(p,"fragment program without an end",w,pos/4); }
        if (p->count==RSX_FP_MAX) { memcpy(w,words+pos,16); return fail(p,"fragment program too long",w,pos/4); }
        for (unsigned i=0;i<4;i++) w[i]=halves(words[pos+i]);
        at_word[pos]=(uint16_t)p->count;
        while (depth && open[depth-1].end==pos) { p->inst[open[depth-1].inst].done=(uint16_t)p->count; --depth; }
        unsigned code=(w[0]>>24)&63;
        int flow=w[2]>>31;
        RsxInst n={.temp=RSX_NO_REG,.output=RSX_NO_REG,.mask=(w[0]>>9)&15,.saturate=(w[0]>>31)&1,.half=(w[0]>>7)&1,.precision=(w[0]>>22)&3,.unit=(w[0]>>17)&15,.expand=(w[0]>>21)&1,
            .test=(w[1]>>18)&7,.test_reg=(w[1]>>31)&1,.end=w[0]&1};
        for (unsigned i=0;i<4;i++) n.test_swizzle[i]=(w[1]>>(21+2*i))&3;
        if ((w[0]>>8)&1) n.set_cc=(uint8_t)(1+((w[1]>>30)&1));
        if (!((w[0]>>30)&1)) n.temp=(w[0]>>1)&63;
        if (!n.half && n.temp!=RSX_NO_REG && n.temp>=48) return fail(p,"fragment destination register out of range",w,pos/4);
        unsigned length=4;
        if (flow) {
            n.temp=RSX_NO_REG; n.set_cc=0;
            switch (code) {
            case 0: n.op=RSX_BRK; break;
            case 2: case 3: case 4: { // IFE, LOOP, REP
                uint32_t other=w[2]&0x7fffffff,end=w[3]; // word offsets
                n.op=code==2?RSX_IF:RSX_LOOP;
                if (depth==16) return fail(p,"fragment control flow nested too deeply",w,pos/4);
                if (code!=2) { n.count=(w[2]>>2)&255; n.first=(w[2]>>10)&255; n.step=(w[2]>>19)&255; other=end; }
                if (end<=pos || other<=pos || other>end || end+4>count+4) return fail(p,"fragment control flow target",w,pos/4);
                open[depth].inst=(uint16_t)p->count; open[depth].other=other; open[depth].end=end; ++depth;
                n.target=(uint16_t)(other<sizeof at_word/2?other:0); // word offset until resolved
                break;
            }
            case 5: n.op=RSX_RET; break;
            default: return fail(p,"unsupported fragment flow instruction (CAL)",w,pos/4);
            }
            p->branches=1;
        } else {
            n.op=ops[code];
            if (!n.op && code && code!=61 && code!=62) return fail(p,"unknown fragment opcode",w,pos/4);
            n.scale=(w[2]>>28)&7;
            if (n.scale==4) return fail(p,"fragment result scale",w,pos/4);
            unsigned used=sources[n.op],constant=RSX_NO_REG;
            for (unsigned k=0;k<used;k++) {
                uint32_t s=w[1+k];
                RsxSrc *r=n.src+k;
                unsigned kind=s&3;
                if (kind==3) return fail(p,"fragment source type",w,pos/4);
                r->kind=(uint8_t)(1+kind);
                r->half=(s>>8)&1;
                for (unsigned i=0;i<4;i++) r->swizzle[i]=(s>>(9+2*i))&3;
                r->negate=(s>>17)&1;
                r->absolute=k?(s>>18)&1:(w[1]>>29)&1;
                r->precision=(w[2]>>(19+3*k))&7;
                r->index=(s>>2)&63;
                if (kind==0 && !r->half && r->index>=48) return fail(p,"fragment source register out of range",w,pos/4);
                if (kind==1) {
                    r->index=(w[0]>>13)&15;
                    r->perspective=(w[3]>>31)&1;
                    if ((w[3]>>30)&1) { r->relative=1; r->index=(uint16_t)((w[3]>>19)&2047); p->relative=1; if (r->index>9) return fail(p,"indexed fragment input",w,pos/4); }
                    else if (r->index>14) return fail(p,"fragment input register",w,pos/4);
                    else p->inputs|=1u<<r->index;
                    if (r->relative) p->inputs|=0x3ff0;
                }
                if (kind==2) constant=p->literals;
                if (kind==2) r->index=(uint16_t)p->literals;
            }
            if (constant!=RSX_NO_REG) {
                if (pos+8>count) return fail(p,"fragment constant past the program",w,pos/4);
                for (unsigned i=0;i<4;i++) { uint32_t v=halves(words[pos+4+i]); memcpy(&p->literal[p->literals][i],&v,4); }
                ++p->literals;
                length=8;
            }
            if (n.op>=RSX_TEX && n.op<=RSX_TXL) p->textures|=1u<<n.unit;
            if (n.op==RSX_KIL) p->kills=1;
        }
        for (unsigned i=0;i<4;i++) p->code_hash=(p->code_hash^words[pos+i])*UINT64_C(1099511628211);
        p->inst[p->count++]=n;
        pos+=length;
        if (n.end) break;
    }
    while (depth && open[depth-1].end==pos) { p->inst[open[depth-1].inst].done=(uint16_t)p->count; --depth; }
    if (depth) { static const uint32_t none[4]; return fail(p,"fragment control flow left open",none,pos/4); }
    at_word[pos]=(uint16_t)p->count;
    for (unsigned i=0;i<p->count;i++) if (p->inst[i].op==RSX_IF) {
        unsigned to=at_word[p->inst[i].target];
        if (to==0xffff) { static const uint32_t none[4]; return fail(p,"fragment else target between instructions",none,i); }
        p->inst[i].target=(uint16_t)to;
    }
    p->registers=5; // results are read from R0..R4
    for (unsigned i=0;i<p->count;i++) {
        const RsxInst *n=p->inst+i;
        unsigned most=n->temp==RSX_NO_REG?0:n->half?n->temp/2u:n->temp;
        for (unsigned k=0;k<3;k++) if (n->src[k].kind==RSX_SRC_TEMP) { unsigned r=n->src[k].half?n->src[k].index/2u:n->src[k].index; if (r>most) most=r; }
        if (most+1>p->registers) p->registers=most+1>48?48:most+1;
    }
    p->bytes=4*pos;
    p->hash=hash_words(words,pos); p->code_hash^=p->code_hash>>29;
    return 1;
}

// Numeric helpers. Halves round to nearest even as GPU exports do.
uint16_t rsx_half(float f) {
    uint32_t v; memcpy(&v,&f,4);
    uint32_t sign=(v>>16)&0x8000,e=(v>>23)&255,m=v&0x7fffff;
    if (e==255) return (uint16_t)(sign|0x7c00|(m?0x200:0));
    int x=(int)e-112;
    if (x>=31) return (uint16_t)(sign|0x7c00);
    if (x<=0) {
        if (x<-10) return (uint16_t)sign;
        m|=0x800000;
        unsigned s=(unsigned)(14-x);
        uint32_t r=m>>s,rest=m&((1u<<s)-1),tie=1u<<(s-1);
        return (uint16_t)(sign|(r+(rest>tie || (rest==tie && r&1))));
    }
    uint32_t r=(uint32_t)x<<10|m>>13,rest=m&8191;
    return (uint16_t)(sign|(r+(rest>4096 || (rest==4096 && r&1))));
}
float rsx_unhalf(uint16_t h) {
    uint32_t sign=(uint32_t)(h&0x8000)<<16,e=(h>>10)&31,m=h&1023,v;
    if (!e) { float f=(float)m*0x1p-24f; return sign?-f:f; }
    v=sign|(e==31?255u<<23:(e+112)<<23)|m<<13;
    float f; memcpy(&f,&v,4);
    return f;
}
static float bits(uint32_t v) { float f; memcpy(&f,&v,4); return f; }
static uint32_t raw(float f) { uint32_t v; memcpy(&v,&f,4); return v; }
static float clampf(float v,float lo,float hi) { return v>=lo?(v<=hi?v:hi):lo; } // NaN becomes lo
static float precision(float v,unsigned p) {
    switch (p) {
    case RSX_PREC_HALF: return rsx_unhalf(rsx_half(v));
    case RSX_PREC_FIXED12: return clampf(v,-2,2);
    case RSX_PREC_FIXED9: return clampf(v,-1,1);
    case RSX_PREC_SAT: return clampf(v,0,1);
    default: return v;
    }
}
static int passes(unsigned test,float v) { return (test&1 && v<0) || (test&2 && v==0) || (test&4 && v>0); }
static float lit_power(float b,float e) { return b>0?powf(b,e):e==0?1:0; }
static void compute(const RsxInst *n,const RsxVec a[3],RsxVec *d) {
    const float *x=a[0].v,*y=a[1].v,*z=a[2].v;
    float *o=d->v,s;
#define EACH(expr) for (unsigned i=0;i<4;i++) o[i]=(expr); return
#define ALL(expr) s=(expr); o[0]=o[1]=o[2]=o[3]=s; return
    switch (n->op) {
    case RSX_MOV: EACH(x[i]);
    case RSX_MUL: EACH(x[i]*y[i]);
    case RSX_ADD: EACH(x[i]+y[i]);
    case RSX_MAD: EACH(x[i]*y[i]+z[i]);
    case RSX_DP2: ALL(x[0]*y[0]+x[1]*y[1]);
    case RSX_DP2A: ALL(x[0]*y[0]+x[1]*y[1]+z[0]);
    case RSX_DP3: ALL(x[0]*y[0]+x[1]*y[1]+x[2]*y[2]);
    case RSX_DP4: ALL(x[0]*y[0]+x[1]*y[1]+x[2]*y[2]+x[3]*y[3]);
    case RSX_DPH: ALL(x[0]*y[0]+x[1]*y[1]+x[2]*y[2]+y[3]);
    case RSX_DST: o[0]=1; o[1]=x[1]*y[1]; o[2]=x[2]; o[3]=y[3]; return;
    case RSX_MIN: EACH(x[i]<y[i]?x[i]:y[i]);
    case RSX_MAX: EACH(x[i]>y[i]?x[i]:y[i]);
    case RSX_SLT: EACH(x[i]<y[i]);
    case RSX_SGE: EACH(x[i]>=y[i]);
    case RSX_SLE: EACH(x[i]<=y[i]);
    case RSX_SGT: EACH(x[i]>y[i]);
    case RSX_SNE: EACH(x[i]!=y[i]);
    case RSX_SEQ: EACH(x[i]==y[i]);
    case RSX_SFL: ALL(0);
    case RSX_STR: ALL(1);
    case RSX_SSG: EACH((float)(x[i]>0)-(float)(x[i]<0));
    case RSX_FRC: EACH(x[i]-floorf(x[i]));
    case RSX_FLR: case RSX_ARL: EACH(floorf(x[i]));
    case RSX_RCP: ALL(1/x[0]);
    case RSX_RCC: ALL(clampf(1/x[0],5.42101e-20f,1.884467e19f));
    case RSX_RSQ: ALL(1/sqrtf(fabsf(x[0])));
    // The partial forms of vertex programs return four different values, see NV_vertex_program.
    case RSX_EXP: s=floorf(x[0]); o[1]=x[0]-s; o[2]=exp2f(x[0]); o[0]=exp2f(s); o[3]=1; return;
    case RSX_LOG: { float m=fabsf(x[0]),l; if (!(m>0x1p-126f)) m=0x1p-126f; l=log2f(m); s=floorf(l); o[0]=s; o[1]=m*exp2f(-s); o[2]=l; o[3]=1; return; }
    case RSX_EX2: ALL(exp2f(x[0]));
    case RSX_LG2: ALL(log2f(x[0]));
    case RSX_SIN: ALL(sinf(x[0]));
    case RSX_COS: ALL(cosf(x[0]));
    case RSX_POW: ALL(x[0]==0 && y[0]==0?1:exp2f(y[0]*log2f(x[0])));  // no real power of a negative base
    case RSX_LRP: EACH(x[i]*(y[i]-z[i])+z[i]);
    case RSX_DIV: EACH(x[i]/y[0]);
    case RSX_DIVSQ: EACH(x[i]==0?0:x[i]/sqrtf(y[0]));
    case RSX_LIT: {
        float power=clampf(x[3],-127.9961f,127.9961f),diffuse=x[0]>0?x[0]:0,base=x[1]>0?x[1]:0;
        o[0]=1; o[1]=diffuse; o[2]=x[0]>0?lit_power(base,power):0; o[3]=1; return;
    }
    case RSX_LIF: o[0]=1; o[1]=x[1]>0?x[1]:0; o[2]=x[1]>0?exp2f(x[3]):0; o[3]=1; return;
    case RSX_NRM: s=1/sqrtf(x[0]*x[0]+x[1]*x[1]+x[2]*x[2]); o[0]=x[0]*s; o[1]=x[1]*s; o[2]=x[2]*s; o[3]=o[2]; return;
    case RSX_REFL: s=2*(x[0]*y[0]+x[1]*y[1]+x[2]*y[2]+(x[3]*y[3])); EACH(x[i]-s*y[i]); // as RPCS3
    case RSX_BEM: o[0]=x[0]+y[0]*z[0]+y[1]*z[1]; o[1]=x[1]+y[0]*z[2]+y[1]*z[3]; o[2]=o[0]; o[3]=o[1]; return;
    case RSX_PK2: ALL(bits(rsx_half(x[0])|(uint32_t)rsx_half(x[1])<<16));
    case RSX_UP2: { uint32_t v=raw(x[0]); o[0]=o[2]=rsx_unhalf((uint16_t)v); o[1]=o[3]=rsx_unhalf((uint16_t)(v>>16)); return; }
    case RSX_PK4: { uint32_t v=0; for (unsigned i=0;i<4;i++) v|=(uint32_t)((int)roundf(clampf(x[i],-1,1)*127)&255)<<(8*i); ALL(bits(v)); }
    case RSX_UP4: { uint32_t v=raw(x[0]); EACH(clampf((float)(int8_t)(v>>(8*i))/127.f,-1,1)); }
    case RSX_PKB: { uint32_t v=0; for (unsigned i=0;i<4;i++) v|=(uint32_t)roundf(clampf(x[i],0,1)*255)<<(8*i); ALL(bits(v)); }
    case RSX_UPB: { uint32_t v=raw(x[0]); EACH((float)(v>>(8*i)&255)/255.f); }
    case RSX_PK16: ALL(bits((uint32_t)roundf(clampf(x[0],0,1)*65535)|(uint32_t)roundf(clampf(x[1],0,1)*65535)<<16));
    case RSX_UP16: { uint32_t v=raw(x[0]); o[0]=o[2]=(float)(v&65535)/65535.f; o[1]=o[3]=(float)(v>>16)/65535.f; return; }
    case RSX_PKG: { uint32_t v=0; for (unsigned i=0;i<4;i++) { float c=clampf(x[i],0,1); if (i<3) c=c<=.0031308f?c*12.92f:1.055f*powf(c,1/2.4f)-.055f; v|=(uint32_t)roundf(clampf(c,0,1)*255)<<(8*i); } ALL(bits(v)); }
    case RSX_UPG: { uint32_t v=raw(x[0]); for (unsigned i=0;i<4;i++) { float c=(float)(v>>(8*i)&255)/255.f; o[i]=i<3?(c<=.04045f?c/12.92f:powf((c+.055f)/1.055f,2.4f)):c; } return; }
    default: ALL(0);
    }
#undef EACH
#undef ALL
}

int rsx_run_vertex(const RsxProgram *p,const RsxVertexEnv *e,RsxVec output[16]) {
    RsxVec temp[48],cc[2],result[2];
    int address[2][4]={{0}};
    unsigned stack[8],depth=0,pc=p->start[p->literals],steps=0;
    memset(temp,0,sizeof temp);
    memset(cc,0,sizeof cc);
    for (unsigned i=0;i<16;i++) output[i]=(RsxVec){{0,0,0,1}};
    while (pc<p->count) {
        if (++steps>65536) return 0;
        const RsxInst *n=p->inst+pc;
        unsigned group=pc+1<p->count && p->inst[pc+1].paired?2:1;
        for (unsigned g=0;g<group;g++) {
            const RsxInst *q=n+g;
            RsxVec a[3];
            for (unsigned k=0;k<3;k++) {
                const RsxSrc *s=q->src+k;
                static const RsxVec zero;
                const RsxVec *from=&zero;
                switch (s->kind) {
                case RSX_SRC_TEMP: from=temp+s->index; break;
                case RSX_SRC_INPUT: from=e->input+s->index; break;
                case RSX_SRC_CONST:
                    if (s->relative) from=e->constant+((address[q->address][q->address_component]+s->index)&511);
                    else if (s->index<RSX_VP_CONSTANTS) from=e->constant+s->index;
                    break;
                }
                for (unsigned i=0;i<4;i++) { float v=from->v[s->swizzle[i]]; if (s->absolute) v=fabsf(v); a[k].v[i]=s->negate?-v:v; }
            }
            if (q->op==RSX_TXL) { result[g]=(RsxVec){{0,0,0,0}}; if (e->sample) e->sample(e->user,q->unit,a,a[0].v[3],result+g); }
            else if (q->op<RSX_KIL) { if (q->op==RSX_LG2 && !(a[0].v[0]>1e-10f)) a[0].v[0]=1e-10f; compute(q,a,result+g); } // as RPCS3: no logarithm of zero or less
        }
        unsigned next=pc+group;
        int stop=0,allowed[2][4];
        // Both halves of an instruction test the condition as it was before either writes it.
        for (unsigned g=0;g<group;g++) for (unsigned i=0;i<4;i++) { const RsxInst *q=n+g; allowed[g][i]=q->test==7 || passes(q->test,cc[q->test_reg].v[q->test_swizzle[i]]); }
        for (unsigned g=0;g<group;g++) {
            const RsxInst *q=n+g;
            const int *lane=allowed[g];
            int any=lane[0]|lane[1]|lane[2]|lane[3];
            stop|=q->end;
            if (q->op==RSX_BRA || q->op==RSX_CAL || q->op==RSX_RET) {
                if (q->boolean) any=((e->booleans>>(q->boolean-1))&1)==q->when;
                if (!any) continue;
                if (q->op==RSX_RET) { if (!depth) return 1; next=stack[--depth]; }
                else {
                    if (q->op==RSX_CAL) { if (depth==8) return 0; stack[depth++]=next; }
                    next=q->target;
                }
                stop=0;
                break;
            }
            for (unsigned i=0;i<4;i++) if (q->mask>>i&1 && lane[i]) {
                float v=result[g].v[i];
                if (q->saturate) v=clampf(v,0,1);
                if (q->op==RSX_ARL) { if (q->temp!=RSX_NO_REG) address[q->temp][i]=(int)clampf(v,-1e6f,1e6f); continue; }
                if (q->temp!=RSX_NO_REG) temp[q->temp].v[i]=v;
                if (q->output!=RSX_NO_REG) output[q->output].v[i]=v;
                if (q->set_cc) cc[q->set_cc-1].v[i]=v;
            }
        }
        if (stop) break;
        pc=next;
    }
    return 1;
}

void rsx_read_register(const RsxRegisters *g,unsigned index,int half,float out[4]) {
    if (!half) { for (unsigned i=0;i<4;i++) out[i]=bits(g->r[index%48][i]); return; }
    for (unsigned i=0;i<4;i++) { uint32_t v=g->r[(index/2)%48][(index&1)*2+i/2]; out[i]=rsx_unhalf((uint16_t)(i&1?v>>16:v)); }
}
static void write_register(RsxRegisters *g,const RsxInst *n,unsigned i,float v) {
    if (!n->half) { g->r[n->temp][i]=raw(v); return; }
    uint32_t *w=&g->r[(n->temp/2)%48][(n->temp&1)*2+i/2],h=rsx_half(v);
    *w=i&1?(*w&0xffff)|h<<16:(*w&0xffff0000u)|h;
}
typedef float V4 __attribute__((vector_size(16),may_alias));
typedef int32_t I4 __attribute__((vector_size(16),may_alias));
typedef uint32_t U4 __attribute__((vector_size(16),may_alias));
#define PICK(m,x,y) ((V4)(((I4)(m)&(I4)(x))|(~(I4)(m)&(I4)(y))))
#define ALL4(x) ((V4){(x),(x),(x),(x)})
#define INT4(x) ((I4){(int32_t)(x),(int32_t)(x),(int32_t)(x),(int32_t)(x)})
static inline V4 vload(const void *p) { V4 v; memcpy(&v,p,16); return v; }
static inline float vsum(V4 v,unsigned n) { float s=v[0]+v[1]; if (n>2) s+=v[2]; if (n>3) s+=v[3]; return s; }
static inline V4 vclamp(V4 v,float lo,float hi) { V4 h=ALL4(hi),l=ALL4(lo),t=PICK(v<=h,v,h); return PICK(v>=l,t,l); } // NaN becomes lo
// Four halves at a time, with the results of rsx_half and rsx_unhalf.
static inline U4 half4(V4 v) {
    I4 f=(I4)v,sign=f&INT32_MIN,a=f^sign;
    I4 regular=a<INT4(143<<23),small=a<INT4(113<<23),nan=a>INT4(0x7f800000);
    I4 magic=INT4(126<<23),low=(I4)((V4)a+(V4)magic)-magic;
    I4 odd=(I4)((U4)a<<18)>>31,normal=(I4)((U4)(a+INT4(0xfff-(112<<23))-odd)>>13);
    I4 special=INT4(0x7c00)|(nan&0x200),o=(small&low)|(~small&normal);
    return (U4)((regular&o)|(~regular&special))|(U4)sign>>16;
}
static inline V4 unhalf4(U4 h) {
    I4 o=(I4)((h&0x7fff)<<13),e=o&INT4(0x7c00<<13),sign=(I4)((h&0x8000)<<16),top=INT4(0x7c00<<13);
    o+=INT4(112<<23);
    o+=(e==top)&INT4(112<<23);
    I4 zero=e==INT4(0);
    V4 tiny=(V4)(o+INT4(1<<23))-(V4)INT4(113<<23);
    return (V4)((zero&(I4)tiny)|(~zero&o)|sign);
}
void rsx_half4(const float in[4],uint16_t out[4]) { U4 h=half4(vload(in)); for (unsigned i=0;i<4;i++) out[i]=(uint16_t)h[i]; }
void rsx_unhalf4(const uint16_t in[4],float out[4]) { V4 v=unhalf4((U4){in[0],in[1],in[2],in[3]}); memcpy(out,&v,16); }
static inline V4 read_half(const RsxRegisters *g,unsigned index) { const uint32_t *w=g->r[(index/2)%48]+(index&1)*2; return unhalf4((U4){w[0]&0xffff,w[0]>>16,w[1]&0xffff,w[1]>>16}); }
static const I4 component_mask[16]={{0,0,0,0},{-1,0,0,0},{0,-1,0,0},{-1,-1,0,0},{0,0,-1,0},{-1,0,-1,0},{0,-1,-1,0},{-1,-1,-1,0},{0,0,0,-1},{-1,0,0,-1},{0,-1,0,-1},{-1,-1,0,-1},{0,0,-1,-1},{-1,0,-1,-1},{0,-1,-1,-1},{-1,-1,-1,-1}};
// The operations most programs consist of, on the whole quad. Results match compute().
static inline int quick(const RsxInst *n,const V4 x[4],const V4 y[4],const V4 z[4],V4 o[4]) {
#define QUAD(expr) for (unsigned l=0;l<4;l++) o[l]=(expr); return 1
#define DOT(k) for (unsigned l=0;l<4;l++) { float s=vsum(x[l]*y[l],k); o[l]=ALL4(s); } return 1
    switch (n->op) {
    case RSX_MOV: QUAD(x[l]);
    case RSX_MUL: QUAD(x[l]*y[l]);
    case RSX_ADD: QUAD(x[l]+y[l]);
    case RSX_MAD: QUAD(x[l]*y[l]+z[l]);
    case RSX_DP2: DOT(2);
    case RSX_DP3: DOT(3);
    case RSX_DP4: DOT(4);
    case RSX_LRP: QUAD(x[l]*(y[l]-z[l])+z[l]);
    case RSX_MIN: QUAD(PICK(x[l]<y[l],x[l],y[l]));
    case RSX_MAX: QUAD(PICK(x[l]>y[l],x[l],y[l]));
    default: return 0;
    }
#undef QUAD
#undef DOT
}
static int exact(unsigned op) { // results that keep full precision despite a precision field
    return op==RSX_NRM || op==RSX_MAX || op==RSX_MIN || op==RSX_COS || op==RSX_SIN || op==RSX_REFL || op==RSX_FRC || op==RSX_LIT || op==RSX_LIF || op==RSX_LG2;
}
unsigned rsx_run_fragment(const RsxProgram *p,const RsxFragmentEnv *e,RsxRegisters lane[4]) {
    RsxVec cc[4][2];
    struct { unsigned saved,taken,entry,left,active; int loop,counter; } stack[17];
    unsigned depth=0,active=15,alive=15,steps=0;
    memset(cc,0,sizeof cc);
    for (unsigned pc=0;;) {
        // Leave structures that end here.
        while (depth) {
            unsigned d=depth-1;
            const RsxInst *o=p->inst+stack[d].entry;
            if (!stack[d].loop && pc==o->target && o->target!=o->done && !stack[d].left) { active=stack[d].saved&~stack[d].taken&alive; stack[d].left=1; }
            if (pc!=o->done) break;
            if (stack[d].loop && --stack[d].left && active) { stack[d].counter+=(int8_t)o->step; pc=stack[d].entry+1u; break; }
            active=stack[d].saved&alive;
            --depth;
        }
        if (pc>=p->count || ++steps>65536) break;
        const RsxInst *n=p->inst+pc;
        if (!active && !depth) break;
        unsigned lanes[4]={0}; // components allowed by the condition codes
        if (n->test==7) lanes[0]=lanes[1]=lanes[2]=lanes[3]=15;
        else for (unsigned l=0;l<4;l++) for (unsigned i=0;i<4;i++) if ( passes(n->test,cc[l][n->test_reg].v[n->test_swizzle[i]])) lanes[l]|=1u<<i;
        unsigned any=0;
        for (unsigned l=0;l<4;l++) if (lanes[l]) any|=1u<<l;
        ++pc;
        switch (n->op) {
        case RSX_IF:
            stack[depth].saved=active; stack[depth].taken=any; stack[depth].entry=pc-1; stack[depth].left=0; stack[depth].loop=0; ++depth;
            active&=any; continue;
        case RSX_LOOP:
            stack[depth].saved=active; stack[depth].entry=pc-1; stack[depth].left=n->count; stack[depth].loop=1; stack[depth].counter=n->first; ++depth;
            active&=any;
            if (!n->count || !active) { active=stack[--depth].saved&alive; pc=n->done; }
            continue;
        case RSX_BRK:
            for (unsigned d=depth;d-->0;) { if (stack[d].loop) break; stack[d].saved&=~(active&any); }
            active&=~any; continue;
        case RSX_RET: for (unsigned d=0;d<depth;d++) stack[d].saved&=~(active&any); active&=~any; if (!depth && !active) return alive; continue;
        case RSX_KIL: alive&=~(active&any); active&=alive; continue;
        case RSX_NOP: if (n->end) return alive; continue;
        }
        union { V4 q[4]; RsxVec v[4]; } a[3],out;
        for (unsigned k=0;k<3;k++) {
            const RsxSrc *s=n->src+k;
            if (!s->kind) { memset(a+k,0,sizeof a[k]); continue; }
            int half=s->kind==RSX_SRC_TEMP && s->half,plain=!s->precision || (half && s->precision==RSX_PREC_HALF);
            if (plain && (s->kind!=RSX_SRC_INPUT || (!s->relative && !s->perspective && (s->index<1 || s->index>2)))) {
                const I4 order={s->swizzle[0],s->swizzle[1],s->swizzle[2],s->swizzle[3]},keep=INT4(s->absolute?0x7fffffff:-1),flip=INT4(s->negate?INT32_MIN:0);
                if (s->kind==RSX_SRC_CONST) { V4 t=__builtin_shuffle(vload(p->literal[s->index]),order); t=(V4)(((I4)t&keep)^flip); for (unsigned l=0;l<4;l++) a[k].q[l]=t; continue; }
                for (unsigned l=0;l<4;l++) {
                    V4 t=half?read_half(lane+l,s->index):vload(s->kind==RSX_SRC_TEMP?(const void*)lane[l].r[s->index%48]:(const void*)e->input[s->index][l].v);
                    a[k].q[l]=(V4)(((I4)__builtin_shuffle(t,order)&keep)^flip);
                }
                continue;
            }
            for (unsigned l=0;l<4;l++) {
            float v[4]={0};
            unsigned prec=s->precision;
            if (s->kind==RSX_SRC_TEMP) { rsx_read_register(lane+l,s->index,s->half,v); if (s->half && prec==RSX_PREC_HALF) prec=0; }
            else if (s->kind==RSX_SRC_CONST) memcpy(v,p->literal[s->index],16);
            else if (s->kind==RSX_SRC_INPUT) {
                unsigned index=s->index;
                if (s->relative) { int counter=0; for (unsigned d=depth;d-->0;) if (stack[d].loop) { counter=stack[d].counter; break; } index=4+((unsigned)counter+s->index)%10; }
                memcpy(v,e->input[index][l].v,16);
                if (index==1 || index==2) { for (unsigned i=0;i<4;i++) v[i]=clampf(v[i],0,1); prec=0; }
                if (s->perspective && index>=4 && index<=13) for (unsigned i=0;i<4;i++) v[i]*=e->inverse_w[l];
            }
            for (unsigned i=0;i<4;i++) {
                float f=v[s->swizzle[i]];
                if (prec==RSX_PREC_SAT) f=precision(f,prec);
                if (s->absolute) f=fabsf(f);
                if (prec && prec!=RSX_PREC_SAT) f=precision(f,prec);
                a[k].v[l].v[i]=s->negate?-f:f;
            }
            }
        }
        if (n->op>=RSX_TEX && n->op<=RSX_TXL) {
            float extra[4];
            if (n->op==RSX_TXP) for (unsigned l=0;l<4;l++) for (unsigned i=0;i<3;i++) a[0].v[l].v[i]/=a[0].v[l].v[3];
            for (unsigned l=0;l<4;l++) extra[l]=a[1].v[l].v[0];
            memset(&out,0,sizeof out);
            if (e->sample) e->sample(e->user,n->unit,a[0].v,n->op==RSX_TXB?1:n->op==RSX_TXL?2:n->op==RSX_TXD?3:0,extra,a[1].v,a[2].v,out.v);
            if (n->expand) for (unsigned l=0;l<4;l++) out.q[l]=out.q[l]*2-1;
        } else if (n->op==RSX_DDX || n->op==RSX_DDY) {
            for (unsigned l=0;l<4;l++) out.q[l]=n->op==RSX_DDX?a[0].q[l|1]-a[0].q[l&2]:a[0].q[l|2]-a[0].q[l&1];
        } else if (!quick(n,a[0].q,a[1].q,a[2].q,out.q)) for (unsigned l=0;l<4;l++) { RsxVec s[3]={a[0].v[l],a[1].v[l],a[2].v[l]}; compute(n,s,out.v+l); }
        unsigned prec=n->precision?n->precision:n->half?RSX_PREC_HALF:0;
        if (n->test==7 && !n->set_cc && (!prec || prec==RSX_PREC_HALF || n->saturate || exact(n->op))) {
            if (n->temp!=RSX_NO_REG) for (unsigned l=0;l<4;l++) if (active>>l&1) {
                V4 v=out.q[l];
                if (n->scale) v=n->scale<4?v*(float)(1<<n->scale):v/(float)(1<<(n->scale-4));
                if (n->saturate) v=vclamp(v,0,1);
                if (!n->half) {
                    if (prec && !n->saturate && !exact(n->op)) v=unhalf4(half4(v));
                    I4 m=component_mask[n->mask&15]; V4 old=vload(lane[l].r[n->temp]); v=PICK(m,v,old); memcpy(lane[l].r[n->temp],&v,16);
                } else {
                    U4 h=half4(v),m=(U4)component_mask[n->mask&15]&0xffff; h&=m;
                    uint32_t *w=lane[l].r[(n->temp/2)%48]+(n->temp&1)*2;
                    w[0]=(w[0]&~(m[0]|m[1]<<16))|h[0]|h[1]<<16; w[1]=(w[1]&~(m[2]|m[3]<<16))|h[2]|h[3]<<16;
                }
            }
        } else for (unsigned l=0;l<4;l++) if (active>>l&1) for (unsigned i=0;i<4;i++) if (n->mask>>i&1 && lanes[l]>>i&1) {
            float v=out.v[l].v[i];
            if (n->scale) v=n->scale<4?v*(float)(1<<n->scale):v/(float)(1<<(n->scale-4));
            if (n->saturate) v=clampf(v,0,1);
            else if (prec && !exact(n->op)) v=precision(v,prec);
            if (n->temp!=RSX_NO_REG) write_register(lane+l,n,i,v);
            if (n->set_cc) cc[l][n->set_cc-1].v[i]=v;
        }
        if (n->end && !depth) break;
    }
    return alive;
}
