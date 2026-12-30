// SPDX-License-Identifier: MIT
// Predecoded block cache. A block stores one handler per instruction, ends at
// control flow or at a 4 KiB boundary, and stays valid until a store or a host
// write touches its page. No executable host memory is required.
#include "ppu.h"
#include "ppu_jit.h"
#include "platform.h"
#include <stdlib.h>

enum { SLOTS=PPU_SLOTS, BLOCK_OPS=PPU_BLOCK, POOL=1<<19, WARM=16, HOT=3 };
typedef struct { PpuFn fn; uint32_t word; } DecodedOp;
typedef struct {
    uint32_t pc,version,first;
    uint16_t count;
    uint8_t control,service,valid;
    unsigned runs;
    uint8_t heat; // starts of a time slice at this address
} Block;
struct PpuCache {
    Block slot[SLOTS];
    PpuEntryPoint entry[SLOTS]; // native code of the block in the same slot
    DecodedOp *pool;
    uint32_t used;
    PpuJit *jit;
    int interpret;
    unsigned hot;
    PpuCacheStats stats;
};

PpuCache *ppu_cache_create(void) {
    PpuCache *k=calloc(1,sizeof *k);
    if (!k) return NULL;
    k->pool=malloc(POOL*sizeof *k->pool);
    if (!k->pool) { free(k); return NULL; }
    for (unsigned i=0;i<SLOTS;i++) k->entry[i].pc=1; // never a program counter
    k->jit=ppu_jit_create();
    k->hot=HOT;
    return k;
}
void ppu_cache_interpret(PpuCache *k) { k->interpret=1; }
void ppu_cache_heat(PpuCache *k,unsigned slices) { k->hot=slices; }
void ppu_cache_destroy(PpuCache *k) {
    if (!k) return;
    ppu_jit_destroy(k->jit);
    free(k->pool);
    free(k);
}
const PpuCacheStats *ppu_cache_stats(const PpuCache *k) { return &k->stats; }
const PpuJitInfo *ppu_cache_jit(const PpuCache *k) { return ppu_jit_info(k->jit); }

static void drop_all(PpuCache *k) {
    for (unsigned i=0;i<SLOTS;i++) { k->slot[i].valid=0; k->entry[i].pc=1; }
    k->used=0;
    ppu_jit_reset(k->jit);
}
static Block *build(PpuCache *k,Block *b,Ppu *c) {
    if (k->used+BLOCK_OPS>POOL || ppu_jit_full(k->jit)) drop_all(k);
    uint32_t pc=c->pc,page=pc>>CODE_SHIFT;
    const uint8_t *p=pc&3?NULL:guest_map_at(c->map,pc,4);
    if (!p) return NULL;
    // Mark first: a store by another thread either sees the mark or is seen below.
    __atomic_store_n(c->map->code+page,1,__ATOMIC_SEQ_CST);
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
    ++k->stats.decoded;
    return b;
}
static void compile(PpuCache *k,const Block *b) {
    if (k->interpret) return;
    PpuJitOp ops[BLOCK_OPS];
    for (unsigned i=0;i<b->count;i++) ops[i]=(PpuJitOp){k->pool[b->first+i].fn,k->pool[b->first+i].word};
    void *native=ppu_jit_compile(k->jit,b->pc,ops,b->count,b->control);
    if (native) k->entry[(b->pc>>2)&(SLOTS-1)]=(PpuEntryPoint){b->pc,b->version,native};
}
static void install(void *user,PpuEntryPoint p) { ((PpuCache*)user)->entry[(p.pc>>2)&(SLOTS-1)]=p; }
// Time slices end at arbitrary places, so their start addresses sample the hot code.
static void sample(PpuCache *k,const Ppu *c) {
    Block *b=k->slot+((c->pc>>2)&(SLOTS-1));
    if (k->interpret || !k->jit || !b->valid || b->pc!=c->pc || b->heat==k->hot || b->version!=c->map->version[c->pc>>CODE_SHIFT]) return;
    if (++b->heat==k->hot && !ppu_jit_region(k->jit,c->map,c->pc,b->version,install,k)) return;
}
PpuStatus ppu_cache_run(PpuCache *k,Ppu *c,uint64_t budget) {
    uint64_t end=c->steps+budget;
    if (budget>=128) sample(k,c);
    while (c->steps<end) {
        unsigned at=(c->pc>>2)&(SLOTS-1);
        Block *b=k->slot+at;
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
        const PpuEntryPoint *entry=k->entry+at;
        int native=entry->pc==b->pc && entry->version==b->version;
        if (!native && k->jit && ++b->runs==WARM) { compile(k,b); native=entry->pc==b->pc && entry->version==b->version; }
        if (native) {
            uint64_t before=c->steps; // system calls write the counter while native code runs
            PpuJitContext context={(int64_t)(end-c->steps),0,end};
            uint64_t old=platform_float_enter(0,0);
            c->host_scalar_mode=platform_float_mode(c->fpscr&3,0);
            c->host_vector_mode=platform_float_mode(0,c->vnj);
            if (c->fpscr&3) platform_float_enter(c->fpscr&3,0);
            uint32_t out=ppu_jit_enter(k->jit,c,entry->native,k->entry,&context);
            platform_float_leave(old);
            c->steps=end-(uint64_t)context.left;
            if (c->steps-before>context.translated) k->stats.native+=c->steps-before-context.translated; // the rest went through handlers
            if (out==PPU_JIT_SERVICE) return PPU_OK; // a system call may have switched threads
            PpuStatus rc=(PpuStatus)out;
            if (rc==PPU_REDECODE) { c->pc+=4; ++c->steps; }
            else if (rc) { if (rc==PPU_STOP) ++c->steps; return rc; }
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
