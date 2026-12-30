// SPDX-License-Identifier: MIT
// Predecoded SPU blocks. They end at control flow or at a 1 KiB granule of the
// local store and stay valid until that granule is written.
#include "platform.h"
#include "spu_jit.h"
#include <stdlib.h>
#include <string.h>
typedef struct { uint32_t pc,version; uint8_t count,control,valid; uint16_t runs,churn; uint32_t hash; SpuFn fn[SPU_BLOCK]; } SpuSlot;
struct SpuCache {
    SpuJit *jit;
    unsigned generation;
    SpuSlot slot[SPU_SLOTS];
    SpuEntryPoint entry[SPU_SLOTS];
};
SpuCache *spu_cache_create(struct SpuJit *jit) {
    SpuCache *k=calloc(1,sizeof *k);
    if (!k) return NULL;
    k->jit=jit;
    k->generation=spu_jit_generation(jit);
    for (unsigned i=0;i<SPU_SLOTS;i++) k->entry[i].pc=1; // never a program counter
    return k;
}
void spu_cache_destroy(SpuCache *k) { free(k); }
static SpuSlot *build(SpuSlot *b,Spu *s) {
    uint32_t pc=s->pc,g=pc>>SPU_GRANULE;
    unsigned limit=((1u<<SPU_GRANULE)-(pc&((1u<<SPU_GRANULE)-1)))/4;
    if (limit>SPU_BLOCK) limit=SPU_BLOCK;
    unsigned runs=b->pc==pc?b->runs:0;
    if (b->pc!=pc) b->churn=0;
    b->pc=pc; b->version=s->version[g]; b->count=b->control=b->valid=0;
    while (b->count<limit) {
        int control;
        SpuFn fn=spu_decode(s->ls[(pc>>2)+b->count],&control);
        if (!fn) break; // reported precisely by the single step path
        b->fn[b->count++]=fn;
        if (control) { b->control=1; break; }
    }
    if (!b->count) { b->runs=0; return NULL; }
    // Task systems load the same programs over and over. A block that was worth translating stays so: the next run
    // finds its code by content. Code that is different every time goes back to being counted.
    uint32_t h=2166136261u;
    for (unsigned i=0;i<b->count;i++) h=(h^s->ls[(pc>>2)+i])*16777619u;
    if (h!=b->hash && b->churn<64) ++b->churn;
    b->hash=h;
    b->runs=(uint16_t)(b->churn>=64?0:runs>7?7:runs);
    b->valid=1;
    s->code[g]=1;
    return b;
}
SpuStatus spu_cache_run(SpuCache *k,Spu *s,unsigned budget) {
    SpuStats *stats=s->stats;
    SpuStatus rc=SPU_OK;
    uint64_t cap=stats->limit?stats->limit:1000000;
    if (stats->steps>=cap) return SPU_LIMIT;
    if (budget>cap-stats->steps) budget=(unsigned)(cap-stats->steps);
    int64_t left[2]={budget,0};
    uint64_t old=platform_float_enter(1,1);
    while (left[0]>0 && s->state==SPU_RUNNING) {
        if (s->interrupts) spu_deliver(s);
        unsigned at=(s->pc>>2)&(SPU_SLOTS-1);
        SpuSlot *b=k->slot+at;
        if (!b->valid || b->pc!=s->pc || b->version!=s->version[s->pc>>SPU_GRANULE]) b=build(b,s);
        if (!b || b->count>left[0]) {
            uint64_t before=stats->steps;
            rc=spu_single(s);
            left[0]-=(int64_t)(stats->steps-before);
            if (rc) break;
            continue;
        }
        if (k->jit) {
            if (k->generation!=spu_jit_generation(k->jit)) {
                k->generation=spu_jit_generation(k->jit);
                for (unsigned i=0;i<SPU_SLOTS;i++) k->entry[i].pc=1;
            }
            SpuEntryPoint *entry=k->entry+at;
            if ((entry->pc!=s->pc || entry->version!=b->version) && b->runs<8 && ++b->runs==8) {
                if (spu_jit_full(k->jit)) {
                    b->runs=0;
                    if (!s->shared) { spu_jit_reset(k->jit); continue; }
                    __atomic_store_n(s->full,1,__ATOMIC_RELAXED); // others may be inside the buffer
                }
                void *native=spu_jit_compile(k->jit,b->pc,s->ls+(b->pc>>2),b->fn,b->count,b->control,s->lane+1);
                if (native) *entry=(SpuEntryPoint){b->pc,b->version,native};
            }
            if (entry->pc==s->pc && entry->version==b->version) {
                int64_t before=left[0];
                left[1]=0;
                rc=(SpuStatus)spu_jit_enter(k->jit,s,entry->native,k->entry,left);
                if (rc==SPU_REDECODE) { s->pc=(s->pc+4)&SPU_MASK; --left[0]; rc=SPU_OK; }
                stats->steps+=(uint64_t)(before-left[0]);
                stats->native_steps+=(uint64_t)left[1];
                if (rc) break;
                continue;
            }
        }
        const uint32_t *word=s->ls+(b->pc>>2);
        unsigned n=(unsigned)b->count-b->control,i=0;
        for (;i<n;i++) if (s->pc=b->pc+4*i,__builtin_expect((rc=b->fn[i](s,word[i]))!=SPU_OK,0)) break;
        if (rc) {
            s->pc=(b->pc+4*i)&SPU_MASK;
            stats->steps+=i; left[0]-=i;
            if (rc!=SPU_REDECODE) break;
            s->pc=(s->pc+4)&SPU_MASK;
            ++stats->steps; --left[0];
            rc=SPU_OK;
            continue;
        }
        stats->steps+=n; left[0]-=n;
        s->pc=(b->pc+4*n)&SPU_MASK;
        if (b->control) {
            rc=b->fn[n](s,word[n]);
            if (rc) break;
            ++stats->steps; --left[0];
        }
    }
    platform_float_leave(old);
    stats->pc=(s->state==SPU_STOPPED?s->pc-4:s->pc)&SPU_MASK; // the stop itself when stopped
    stats->opcode=s->ls[stats->pc>>2];
    if (!rc && stats->steps>=cap) return SPU_LIMIT;
    return rc;
}
