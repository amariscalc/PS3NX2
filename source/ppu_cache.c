// SPDX-License-Identifier: MIT
// Predecoded block cache. A block stores one handler per instruction, ends at
// control flow or at a 4 KiB boundary, and stays valid until a store or a host
// write touches its page. No executable host memory is required.
#include "ppu.h"
#include "ppu_jit.h"
#include <stdlib.h>

enum { SLOTS=1<<14, BLOCK_OPS=64, POOL=1<<19 };
typedef struct { PpuFn fn; uint32_t word; } DecodedOp;
typedef struct {
    uint32_t pc,version,first;
    uint16_t count;
    uint8_t control,service,valid;
    unsigned runs;
    PpuNative native;
} Block;
struct PpuCache {
    Block slot[SLOTS];
    DecodedOp *pool;
    uint32_t used;
    PpuJit *jit;
    PpuCacheStats stats;
};

PpuCache *ppu_cache_create(void) {
    PpuCache *k=calloc(1,sizeof *k);
    if (!k) return NULL;
    k->pool=malloc(POOL*sizeof *k->pool);
    if (!k->pool) { free(k); return NULL; }
    k->jit=ppu_jit_create();
    return k;
}
void ppu_cache_destroy(PpuCache *k) {
    if (!k) return;
    ppu_jit_destroy(k->jit);
    free(k->pool);
    free(k);
}
const PpuCacheStats *ppu_cache_stats(const PpuCache *k) { return &k->stats; }
const PpuJitInfo *ppu_cache_jit(const PpuCache *k) { return ppu_jit_info(k->jit); }

static void drop_all(PpuCache *k) {
    for (unsigned i=0;i<SLOTS;i++) k->slot[i].valid=0;
    k->used=0;
    ppu_jit_reset(k->jit);
}
static Block *build(PpuCache *k,Block *b,Ppu *c) {
    if (k->used+BLOCK_OPS>POOL || ppu_jit_full(k->jit)) drop_all(k);
    uint32_t pc=c->pc,page=pc>>CODE_SHIFT;
    const uint8_t *p=pc&3?NULL:guest_map_at(c->map,pc,4);
    if (!p) return NULL;
    unsigned limit=(4096-(pc&4095))/4;
    if (limit>BLOCK_OPS) limit=BLOCK_OPS;
    if (b->valid && b->pc==pc) ++k->stats.retired; // same address, rewritten page
    *b=(Block){.pc=pc,.version=c->map->version[page],.first=k->used};
    while (b->count<limit) {
        uint32_t word;
        memcpy(&word,p+4*b->count,4);
        word=__builtin_bswap32(word);
        int control;
        PpuFn fn=ppu_decode(word,&control);
        if (!fn) break; // the single-step path reports it precisely
        k->pool[k->used+b->count]=(DecodedOp){fn,word};
        ++b->count;
        if (control) { b->control=1; b->service=word>>26==17; break; }
    }
    if (!b->count) return NULL;
    k->used+=b->count;
    b->valid=1;
    c->map->code[page]=1;
    ++k->stats.decoded;
    return b;
}
static void compile(PpuCache *k,Block *b) {
    PpuJitOp ops[BLOCK_OPS];
    for (unsigned i=0;i<b->count;i++) ops[i]=(PpuJitOp){k->pool[b->first+i].fn,k->pool[b->first+i].word};
    b->native=ppu_jit_compile(k->jit,b->pc,ops,b->count,b->control);
}
PpuStatus ppu_cache_run(PpuCache *k,Ppu *c,uint64_t budget) {
    uint64_t end=c->steps+budget;
    while (c->steps<end) {
        Block *b=k->slot+((c->pc>>2)&(SLOTS-1));
        if (!b->valid || b->pc!=c->pc || b->version!=c->map->version[c->pc>>CODE_SHIFT]) b=build(k,b,c);
        else ++k->stats.hits;
        if (!b || b->count>end-c->steps) {
            ++k->stats.fallback;
            uint32_t word=0;
            ppu_read32(c,c->pc,&word);
            PpuStatus rc=ppu_step(c);
            if (rc || word>>26==17) return rc;
            continue;
        }
        if (k->jit && !b->native && ++b->runs==16) compile(k,b);
        if (b->native) {
            uint32_t out=b->native(c);
            PpuStatus rc=(PpuStatus)(out&255);
            unsigned at=out>>8,body=b->count-b->control;
            if (rc && at<body) { // stopped inside the block
                c->pc=b->pc+4*at;
                c->steps+=at;
                if (rc!=PPU_REDECODE) return rc;
                c->pc+=4;
                ++c->steps;
            } else if (rc) return rc;
            else if (b->service) return PPU_OK;
            continue;
        }
        const DecodedOp *op=k->pool+b->first;
        unsigned n=b->count-b->control,i=0;
        PpuStatus rc=PPU_OK;
        for (;i<n;i++,op++) if (__builtin_expect((rc=op->fn(c,op->word))!=PPU_OK,0)) break;
        if (rc) {
            c->pc=b->pc+4*i;
            c->steps+=i;
            if (rc!=PPU_REDECODE) return rc;
            c->pc+=4;
            ++c->steps;
            continue;
        }
        c->steps+=n;
        c->pc=b->pc+4*n;
        if (b->control) {
            rc=op->fn(c,op->word);
            if (rc) return rc;
            ++c->steps;
            // A system call may have parked or switched the guest thread.
            if (b->service) return PPU_OK;
        }
    }
    return PPU_OK;
}
