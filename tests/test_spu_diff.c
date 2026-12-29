// SPDX-License-Identifier: MIT
// SPU semantics against results produced by RPCS3's interpreter.
//   check <file>  compare with the oracle output;   digest  print the integer digest
#include "spu.h"
#include "spu_cases.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static double single(uint32_t v) { float f; memcpy(&f,&v,4); return f; }
static double twin(const uint32_t *w) { uint64_t v=(uint64_t)w[0]<<32|w[1]; double d; memcpy(&d,&v,8); return d; }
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
            int ok=0;
            if (k==1 || k==7) { ok=1; for (unsigned i=0;i<4;i++) if (fabs(single(w[i])-single(r[i]))>fabs(single(r[i]))*0x1p-22 && (k==7 || llabs((long long)(int32_t)w[i]-(int32_t)r[i])>1)) ok=0; }
            // RPCS3's interpreter marks FI below one as unfinished; its recompiler adjusts the exponent as here.
            if (spu_ops[o].word>>21==0x3d4) { ok=1; for (unsigned i=0;i<4;i++) if (llabs((long long)w[i]-r[i])>1 && (c.b[i]&0x3ff)*(c.a[i]&0x7ffff)<=(c.b[i]&0x7ffc00)<<9) ok=0; }
            if (k==2) { ok=1; for (unsigned i=0;i<4;i++) if (fabs(single(w[i])-single(r[i]))>(fabs(single(c.a[i])*single(c.b[i]))+fabs(single(c.t[i])))*0x1p-22) ok=0; }
            if (k==3) { ok=1; for (unsigned i=0;i<2;i++) if (spu_ops[o].word>>21==0x3b9?w[2*i+1]!=r[2*i+1]||llabs((long long)w[2*i]-r[2*i])>1:fabs(twin(w+2*i)-twin(r+2*i))>fabs(twin(r+2*i))*0x1p-51) ok=0; }
            if (k==4) { ok=1; for (unsigned i=0;i<2;i++) if (fabs(twin(w+2*i)-twin(r+2*i))>(fabs(twin(c.a+2*i)*twin(c.b+2*i))+fabs(twin(c.t+2*i)))*0x1p-50) ok=0; }
            if (ok) { ++loose; continue; }
            ++bad;
            if (!miss++) fprintf(stderr,"%s %08x a=%08x %08x %08x %08x b=%08x %08x %08x %08x t=%08x %08x %08x %08x\n want %08x %08x %08x %08x got %08x %08x %08x %08x\n",
                spu_ops[o].name,c.op,c.a[0],c.a[1],c.a[2],c.a[3],c.b[0],c.b[1],c.b[2],c.b[3],c.t[0],c.t[1],c.t[2],c.t[3],w[0],w[1],w[2],w[3],r[0],r[1],r[2],r[3]);
        }
        if (miss) fprintf(stderr,"%s: %u/%u differ\n",spu_ops[o].name,miss,SPU_CASES);
    }
    spu_destroy(s);
    if (check) printf("%s: %u SPU opcodes, %u cases against RPCS3, %u mismatches, %u within rounding\n",bad?"FAIL":"PASS",SPU_OP_COUNT,SPU_OP_COUNT*SPU_CASES,bad,loose);
    else printf("SPU digest %016llx\n",(unsigned long long)digest);
    return bad!=0;
}
