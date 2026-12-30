// SPDX-License-Identifier: MIT
// Random SPU programs: single steps, block cache and native code must agree on
// registers, local store, program counter and step counts.
#include "spu_jit.h"
#include "spu_cases.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t pick(uint64_t *s) {
    uint32_t r=spu_random(s),k=r%100,rt=2+(r>>8)%14,ra=2+(r>>12)%14,rb=2+(r>>16)%14,x=spu_random(s);
    if (k<8) return 0x34000000u|(x&63)<<14|126u<<7|rt;     // lqd
    if (k<15) return 0x24000000u|(x&63)<<14|126u<<7|rt;    // stqd
    if (k<18) return 0x33800000u|(x&31)<<9|rt;             // lqr, reads code or data
    if (k<20) return 0x38800000u|rb<<14|126u<<7|rt;        // lqx
    if (k<21) return 0x20800000u|(0x1000+(x&255)*4)<<7|rt; // stqa
    if (k<22) return (0x10du<<21)|(16+(x&3))<<7|rt;        // MFC parameters
    if (k<24) return (0x1f4u+(x&3))<<21|(x>>4&127)<<14|126u<<7|rt;
    const SpuOp *o=spu_ops+x%SPU_OP_COUNT;
    uint32_t f=spu_random(s);
    switch (o->form) {
    case 0: return o->word|rb<<14|ra<<7|rt;
    case 1: return o->word|(f&127)<<14|ra<<7|rt;
    case 2: return o->word|(o->word>>21<0x3b4?140+f%60:120+f%60)<<14|ra<<7|rt;
    case 3: return o->word|(f&1023)<<14|ra<<7|rt;
    case 4: return o->word|(f&65535)<<7|rt;
    case 5: return o->word|(f&0x3ffff)<<7|rt;
    default: return o->word|rt<<21|rb<<14|ra<<7|(2+(f>>8)%14);
    }
}
static void setup(Spu *s,unsigned seed) {
    uint64_t r=seed*7919u+17;
    unsigned at=0;
    memset(s->ls,0,SPU_LS);
    for (unsigned i=0;i<4096;i++) s->ls[0x4000/4+i]=spu_random(&r);
    for (unsigned i=2;i<16;i++) for (unsigned k=0;k<4;k++) s->r[i][k]=spu_value(&r,(int)(i&1));
    s->r[126][0]=0x4000; s->r[127][0]=30;
    unsigned n=20+spu_random(&r)%180;
    s->pc=(spu_random(&r)&0x3f)*4;                       // different granule alignment
    at=s->pc/4;
    unsigned start=at;
    for (unsigned i=0;i<n;i++) {
        if (spu_random(&r)%16==0) { // forward branch over one instruction
            static const uint32_t kinds[]={0x20000000,0x21000000,0x22000000,0x23000000,0x32000000};
            s->ls[at++]=kinds[spu_random(&r)%5]|2u<<7|(2+spu_random(&r)%14);
        }
        if (i>8 && spu_random(&r)%24==0) { // a block that repeats itself
            unsigned body=1+spu_random(&r)%(seed%3?6:26);
            s->ls[at++]=0x40200000u;                       // a branch over one instruction may land here
            s->ls[at++]=0x40800000u|(2+spu_random(&r)%30)<<7|124; // il r124,n
            unsigned top=at;
            while (body--) s->ls[at++]=pick(&r);
            s->ls[at++]=0x1c000000u|1023u<<14|124u<<7|124; // ai r124,r124,-1
            s->ls[at]=(spu_random(&r)%2?0x21000000u:0x23000000u)|((top-at)&0xffff)<<7|124; at++;
        }
        s->ls[at++]=pick(&r);
    }
    if (seed%5==0) { // rewrite an instruction of the running loop with another valid one
        s->ls[at++]=0x34000000u|0u<<14|125u<<7|20; s->ls[at++]=0x24000000u|0u<<14|125u<<7|20;
        s->r[125][0]=start*4;
        s->ls[at++]=0x24000000u|0u<<14|125u<<7|21;
        for (unsigned k=0;k<4;k++) s->r[21][k]=s->ls[(start&~3u)+k];
        if (seed%10==0) s->r[21][3]=pick(&r)&0xfffff000u?0x1c004102u:0x1c004102u; // ai r2,r2,1
    }
    s->ls[at++]=0x1cffffffu;                             // ai r127,r127,-1
    s->ls[at]=0x21000000u|((start-at)&0xffff)<<7|127; at++; // brnz
    s->ls[at++]=(uint32_t)seed%97;
    s->state=SPU_RUNNING;
}
int main(int argc,char **argv) {
    SpuStats sa={.limit=UINT64_MAX},sb=sa,sc=sa;
    Spu *a=spu_create(NULL,0,NULL,&sa),*b=spu_create(NULL,0,NULL,&sb),*c=spu_create(NULL,0,NULL,&sc);
    SpuJit *jit=spu_jit_create();
    assert(a && b && c);
    unsigned programs=argc>1?(unsigned)atoi(argv[1]):700;
    uint64_t total=0;
    for (unsigned n=0;n<programs;n++) {
        sa.steps=sb.steps=sc.steps=0;
        if (n%8==0) { if (b->cache) spu_cache_destroy(b->cache); if (c->cache) spu_cache_destroy(c->cache);
            b->cache=spu_cache_create(NULL); c->cache=spu_cache_create(jit); assert(b->cache && c->cache); }
        setup(a,n); setup(b,n); setup(c,n);
        spu_touch(b,0,SPU_LS); spu_touch(c,0,SPU_LS);
        SpuStatus ra=0,rb=0,rc=0;
        for (unsigned slice=0;slice<40000 && a->state==SPU_RUNNING && !ra;slice++) {
            unsigned some=97+300*(n%7); ra=spu_run(a,some); rb=spu_run(b,some); rc=spu_run(c,some);
            for (unsigned k=0;k<2;k++) {
                Spu *t=k?c:b;
                int same=ra==(k?rc:rb) && sa.steps==(k?sc.steps:sb.steps) && a->pc==t->pc && a->state==t->state && !memcmp(a->r,t->r,sizeof a->r)
                    && !memcmp(a->ls,t->ls,SPU_LS) && a->lsa==t->lsa && a->eal==t->eal && a->size==t->size;
                if (same) continue;
                printf("program %u %s: status %d/%d steps %llu/%llu pc %x/%x\n",n,k?"native":"cache",ra,k?rc:rb,(unsigned long long)sa.steps,
                    (unsigned long long)(k?sc.steps:sb.steps),(unsigned)a->pc,(unsigned)t->pc);
                for (unsigned i=0;i<128;i++) if (memcmp(a->r[i],t->r[i],16)) printf("r%u %08x %08x %08x %08x / %08x %08x %08x %08x\n",i,a->r[i][0],a->r[i][1],a->r[i][2],a->r[i][3],t->r[i][0],t->r[i][1],t->r[i][2],t->r[i][3]);
                for (unsigned i=a->pc/4>40?a->pc/4-40:0;i<a->pc/4+2;i++) printf("%s%08x",i%8?" ":"\n",a->ls[i]);
                puts(""); return 1;
            }
        }
        assert(ra || a->state==SPU_STOPPED);
        total+=sc.steps;
    }
    const SpuJitInfo *i=spu_jit_info(jit);
    printf("PASS: %u random SPU programs agree (%s, %u blocks, %u loops, %u shared, %u inlined, %u called, %.1f%% translated at run time)\n",
        programs,i->backend,i->blocks,i->loops,i->shared,i->inlined,i->called,100.0*(double)sc.native_steps/(double)total);
    spu_cache_destroy(b->cache); spu_cache_destroy(c->cache);
    spu_destroy(a); spu_destroy(b); spu_destroy(c); spu_jit_destroy(jit);
}
