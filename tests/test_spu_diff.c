// SPDX-License-Identifier: MIT
// SPU semantics against results produced by RPCS3's interpreter.
//   check <file>  compare with the oracle output;   digest  print the integer digest
#include "spu.h"
#include "spu_cases.h"
#include <assert.h>
#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static double single(uint32_t v) { float f; memcpy(&f,&v,4); return f; }
static double twin(const uint32_t *w) { uint64_t v=(uint64_t)w[0]<<32|w[1]; double d; memcpy(&d,&v,8); return d; }
// What RPCS3's interpreter yields where it departs from the architecture: products rounded before the sum, everything
// truncated in double precision whatever FPSCR says, and an interpolation product kept in 24 bits.
static float cut(double v) { // truncated to single, tiny results flushed
    int old=fegetround(); fesetround(FE_TOWARDZERO); volatile double d=v; volatile float f=(float)d; fesetround(old);
    return fabsf(f)<0x1p-126f?copysignf(0,f):f;
}
static uint32_t word(float f) { uint32_t v; memcpy(&v,&f,4); return v; }
static int known(const SpuOp *op,const SpuCase *c,const uint32_t w[4]) {
    uint32_t m[4]; unsigned code=op->word>>21;
    if (code==0x3d4) for (unsigned i=0;i<4;i++) {
        uint64_t p=(uint64_t)(c->b[i]&0x3ff)*(c->a[i]&0x7ffff),one=(uint64_t)1<<32; int top=63-__builtin_clzll(p|1);
        if (top>23) p=p>>(top-23)<<(top-23);
        uint64_t v=one-p+((uint64_t)(c->b[i]&0x7ffc00)<<9);
        m[i]=(c->b[i]&0xff800000u)|((uint32_t)(v>>(v>=one?9:8))&0x7fffff);
    } else if (op->kind==2) for (unsigned i=0;i<4;i++) {
        fesetround(FE_TOWARDZERO);
        volatile double p=cut((double)single(c->a[i])*single(c->b[i])),z=single(c->t[i]);
        m[i]=word(cut(strcmp(op->name,"FMA")?strcmp(op->name,"FMS")?z-p:p-z:p+z));
        fesetround(FE_TONEAREST);
    } else if (op->kind==3 || op->kind==4) {
        int old=fegetround(); fesetround(FE_TOWARDZERO);
        for (unsigned i=0;i<2;i++) {
            volatile double x=twin(c->a+2*i),y=twin(c->b+2*i),z=twin(c->t+2*i),p=x*y,r;
            const char *n=op->name;
            if (!strcmp(n,"FRDS")) { volatile float f=(float)x; m[2*i]=word(f); m[2*i+1]=0; continue; }
            r=!strcmp(n,"DFA")?x+y:!strcmp(n,"DFS")?x-y:!strcmp(n,"DFM")?p:!strcmp(n,"DFMA")?p+z:!strcmp(n,"DFMS")?p-z:!strcmp(n,"DFNMS")?z-p:p+z;
            uint64_t v; double d=r; memcpy(&v,&d,8); if (!strcmp(n,"DFNMA")) v^=(uint64_t)1<<63;
            m[2*i]=(uint32_t)(v>>32); m[2*i+1]=(uint32_t)v;
        }
        fesetround(old);
    } else return 0;
    return !memcmp(m,w,16);
}
int main(int argc,char **argv) {
    SpuStats stats={.limit=UINT64_MAX};
    Spu *s=spu_create(NULL,0,NULL,&stats);
    FILE *f=argc>2?fopen(argv[2],"rb"):NULL;
    assert(s && (argc<3 || f));
    uint64_t digest=1469598103934665603u;
    unsigned bad=0,loose=0;
    int check=f!=NULL;
    for (unsigned o=0;o<SPU_OP_COUNT;o++) {
        unsigned miss=0;
        for (unsigned n=0;n<SPU_CASES;n++) {
            SpuCase c=spu_case(o,n);
            memcpy(s->r[2],c.a,16); memcpy(s->r[3],c.b,16); memcpy(s->r[1],c.t,16);
            s->pc=0; s->ls[0]=c.op;
            SpuStatus rc=spu_step(s);
            if (rc) { fprintf(stderr,"%s: status %d\n",spu_ops[o].name,rc); return 1; }
            const uint32_t *r=s->r[spu_ops[o].form==6?4:1];
            int k=spu_ops[o].kind;
            if (!k || k==5) for (unsigned i=0;i<4;i++) digest=(digest^r[i])*1099511628211u;
            if (!check) continue;
            uint32_t w[4];
            assert(fread(w,4,4,f)==4);
            if (!memcmp(w,r,16)) continue;
            // A difference is accepted only when it is exactly what RPCS3's interpreter computes in its own way.
            int ok=known(spu_ops+o,&c,w);
            if (ok) { ++loose; continue; }
            ++bad;
            if (!miss++) fprintf(stderr,"%s %08x a=%08x %08x %08x %08x b=%08x %08x %08x %08x t=%08x %08x %08x %08x\n want %08x %08x %08x %08x got %08x %08x %08x %08x\n",
                spu_ops[o].name,c.op,c.a[0],c.a[1],c.a[2],c.a[3],c.b[0],c.b[1],c.b[2],c.b[3],c.t[0],c.t[1],c.t[2],c.t[3],w[0],w[1],w[2],w[3],r[0],r[1],r[2],r[3]);
        }
        if (miss) fprintf(stderr,"%s: %u/%u differ\n",spu_ops[o].name,miss,SPU_CASES);
    }
    spu_destroy(s);
    if (check) printf("%s: %u SPU opcodes, %u cases against RPCS3, %u mismatches, %u exactly as its interpreter departs from the architecture\n",bad?"FAIL":"PASS",SPU_OP_COUNT,SPU_OP_COUNT*SPU_CASES,bad,loose);
    else printf("SPU digest %016llx\n",(unsigned long long)digest);
    return bad!=0;
}
