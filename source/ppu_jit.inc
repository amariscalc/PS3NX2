// SPDX-License-Identifier: MIT
#include <stdlib.h>
#include <string.h>
// Each block owns a separate page. Once executable, it is never rewritten.
// Only GPR operations are emitted, with no guest addresses or indirect calls.
#if defined(__SWITCH__) && defined(__aarch64__)
#include <switch/result.h>
#include <switch/kernel/jit.h>
#define NATIVE_ARM 1
#define JIT_BACKEND "arm64"
#elif defined(PS3NX2_TEST_JIT) && defined(__linux__) && defined(__x86_64__)
#include <sys/mman.h>
#define TEST_X64 1
#define JIT_BACKEND "x86_64"
#else
#define JIT_BACKEND "interpreter"
#endif

enum Op { ADD64, OR64, XOR64, AND64, SUB64, MUL64 };
typedef struct { enum Op op; unsigned a,b,d,zero,immediate; uint64_t value; } Alu;
enum { BLOCK_LIMIT=32, BLOCK_WORDS=16 };
typedef struct {
    uint32_t guest[BLOCK_WORDS],pc;
    unsigned n;
    Alu ops[BLOCK_WORDS];
    void (*run)(uint64_t *);
#ifdef NATIVE_ARM
    Jit page;
    int created;
#elif defined(TEST_X64)
    void *page;
#endif
} NativeBlock;
typedef struct {
    struct DecodedWord {
        uint32_t word;
        unsigned kind;
        Alu args;
    } *words;
    unsigned hits,transfers,branches;
    NativeBlock *blocks;
    unsigned used,disabled,candidates,decoded_steps;
    const char *failure;
    uint32_t result,failed_pc;
    uint8_t slots[128];
} NativeCache;

#if defined(NATIVE_ARM) || defined(TEST_X64)

static int decode_alu(uint32_t v,Alu *x) {
    unsigned op=v>>26,rt=(v>>21)&31,ra=(v>>16)&31,rb=(v>>11)&31;
    *x=(Alu){.a=ra,.b=rb,.d=rt};
    if (op==14 || op==15) {
        x->zero=!ra;
        x->immediate=1;
        int64_t imm=(int32_t)(v&32767)-(int32_t)(v&32768);
        x->value=(uint64_t)(imm*(op==15?65536:1));
        return 1;
    }
    if (op==7) {
        x->op=MUL64; x->immediate=1;
        x->value=(uint64_t)(int64_t)((int32_t)(v&32767)-(int32_t)(v&32768));
        return 1;
    }
    if (op==24 || op==25 || op==26 || op==27) {
        x->a=rt; x->d=ra; x->immediate=1;
        x->op=op>=26?XOR64:OR64;
        x->value=(uint64_t)(v&65535)<<((op&1)?16:0);
        return 1;
    }
    if (op!=31) return 0;
    switch (v&2047) {
    case 266<<1: return 1;
    case 40<<1: x->a=rb; x->b=ra; x->op=SUB64; return 1;
    case 233<<1: x->op=MUL64; return 1;
    case 444<<1: x->op=OR64; break;
    case 316<<1: x->op=XOR64; break;
    case 28<<1: x->op=AND64; break;
    default: return 0;
    }
    x->a=rt; x->d=ra;
    return 1;
}
static int compile_block(NativeBlock *b,Ppu *c,NativeCache *cache) {
    Alu *ops=b->ops;
    for (unsigned i=0;i<BLOCK_WORDS;i++) {
        uint32_t v;
        if (ppu_read32(c,c->pc+4*i,&v) || !decode_alu(v,ops+i)) break;
        b->guest[i]=v;
        b->n=i+1;
    }
    if (b->n<4) { b->n=0; return 0; }
    b->pc=c->pc;
    ++cache->candidates;
    if (cache->failure) return 1;
#ifdef PS3NX2_SIMULATE_JIT_FAILURE
    cache->failure="simulation";
    return -1;
#endif
#ifdef NATIVE_ARM
    Result result=jitCreate(&b->page,4096);
    if (R_FAILED(result)) {
        cache->failure=result==MAKERESULT(Module_Libnx,LibnxError_JitUnavailable)?
            "jitCreate/JitUnavailable":"jitCreate";
        cache->result=result;
        return -1;
    }
    b->created=1;
    result=jitTransitionToWritable(&b->page);
    if (R_FAILED(result)) {
        cache->failure="jitTransitionToWritable";
        cache->result=result;
        return -1;
    }
    uint32_t *p=jitGetRwAddr(&b->page);
    if (!p) { cache->failure="jitGetRwAddr"; return -1; }
    *p++=0xd503245fu; // BTI c, a hint on earlier CPUs
#else
    b->page=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (b->page==MAP_FAILED) return -1;
    uint8_t *p=b->page;
#endif
    for (unsigned i=0;i<b->n;i++) {
        Alu x=ops[i];
#ifdef NATIVE_ARM
        // x0 points at GPRs. x1 and x2 are scratch operands.
        static const uint32_t insn[]={0x8b020021,0xaa020021,0xca020021,0x8a020021,0xcb020021,0x9b027c21};
        *p++=x.zero?0xaa1f03e1u:0xf9400001u|(x.a<<10);
        if (x.immediate) {
            uint32_t imm=(uint32_t)x.value;
            *p++=(x.value>>63)?0x92800002u|((~imm&65535)<<5):0xd2800002u|((imm&65535)<<5);
            *p++=0xf2a00002u|((imm>>16)<<5);
        } else *p++=0xf9400002u|(x.b<<10);
        *p++=insn[x.op];
        *p++=0xf9000001u|(x.d<<10);
#else
        static const uint8_t insn[]={0x01,0x09,0x31,0x21,0x29};
        uint32_t off;
        if (x.zero) { *p++=0x31; *p++=0xc0; }
        else {
            *p++=0x48; *p++=0x8b; *p++=0x87;
            off=x.a*8; memcpy(p,&off,4); p+=4;
        }
        if (x.immediate) {
            *p++=0x48; *p++=0xb9; memcpy(p,&x.value,8); p+=8;
        } else {
            *p++=0x48; *p++=0x8b; *p++=0x8f;
            off=x.b*8; memcpy(p,&off,4); p+=4;
        }
        *p++=0x48;
        if (x.op==MUL64) { *p++=0x0f; *p++=0xaf; *p++=0xc1; }
        else { *p++=insn[x.op]; *p++=0xc8; }
        *p++=0x48; *p++=0x89; *p++=0x87;
        off=x.d*8; memcpy(p,&off,4); p+=4;
#endif
    }
#ifdef NATIVE_ARM
    *p=0xd65f03c0u;
    result=jitTransitionToExecutable(&b->page);
    if (R_FAILED(result)) {
        cache->failure="jitTransitionToExecutable";
        cache->result=result;
        return -1;
    }
    void *entry=jitGetRxAddr(&b->page);
    if (!entry) { cache->failure="jitGetRxAddr"; return -1; }
#else
    *p=0xc3;
    if (mprotect(b->page,4096,PROT_READ|PROT_EXEC)) return -1;
    void *entry=b->page;
#endif
    memcpy(&b->run,&entry,sizeof b->run);
    return 1;
}
static void execute_alu(Ppu *c,const Alu *op) {
    uint64_t a=op->zero?0:c->gpr[op->a];
    uint64_t v=op->immediate?op->value:c->gpr[op->b];
    switch (op->op) {
    case ADD64: a+=v; break;
    case SUB64: a-=v; break;
    case MUL64: a*=v; break;
    case AND64: a&=v; break;
    case OR64: a|=v; break;
    case XOR64: a^=v; break;
    }
    c->gpr[op->d]=a;
}

// Direct mapping by PC, tagged by the complete instruction. Always fetch again
// after a store. Branch destinations are relative to the live PC, never the tag.
static inline unsigned portable_step(NativeCache *cache,Ppu *c,unsigned left) {
    if (!cache->words) cache->words=calloc(1024,sizeof *cache->words);
    if (!cache->words) return 0;
    unsigned done=0;
    while (done<left && done<BLOCK_WORDS) {
        uint32_t word;
        if (ppu_read32(c,c->pc,&word)) break;
        struct DecodedWord *slot=cache->words+((c->pc>>2)&1023);
        Alu *x=&slot->args;
        unsigned op=word>>26;
        if (!slot->kind || slot->word!=word) {
            slot->word=word;
            slot->kind=0;
            if (decode_alu(word,x)) slot->kind=1;
            else if (op>=32 && op<=45) {
                slot->kind=2;
                x->value=(uint64_t)(int64_t)((int32_t)(word&32767)-(int32_t)(word&32768));
            } else if (op==18) {
                slot->kind=3;
                x->value=(word&0x1fffffc)-(word&0x2000000);
            } else break;
        } else ++cache->hits;
        uint32_t next=c->pc+4;
        if (slot->kind==1) execute_alu(c,x);
        else if (slot->kind==2) {
            uint64_t addr=(x->a?c->gpr[x->a]:0)+x->value;
            // Keep MMIO callbacks and precise faults on the interpreter path.
            if (c->io && (uint32_t)addr>=0xe0000000u) break;
            if (ppu_d_transfer(c,op,x->d,x->a,addr)!=PPU_OK) break;
            ++cache->transfers;
        } else {
            if (word&1) c->lr=next;
            next=(word&2?0:c->pc)+(uint32_t)x->value;
            ++cache->branches;
        }
        c->pc=next;
        ++c->steps;
        ++done;
    }
    cache->decoded_steps+=done;
    return done;
}
static unsigned native_step(NativeCache *cache,Ppu *c,unsigned left) {
    if (cache->disabled || left<4) return 0;
    unsigned slot=(c->pc>>2)&127;
    while (cache->slots[slot] && cache->blocks[cache->slots[slot]-1].pc!=c->pc)
        slot=(slot+1)&127;
    if (!cache->slots[slot]) {
        if (cache->used==BLOCK_LIMIT) return 0;
        if (!cache->blocks) {
            cache->blocks=calloc(BLOCK_LIMIT,sizeof *cache->blocks);
            if (!cache->blocks) { cache->failure="calloc"; cache->failed_pc=c->pc; cache->disabled=1; return 0; }
        }
        int rc=compile_block(&cache->blocks[cache->used],c,cache);
        if (!rc) return 0;
        ++cache->used;
        if (rc<0) {
            if (!cache->failure) cache->failure="native mapping";
            cache->failed_pc=c->pc;
            // The decoded block remains usable without an executable mapping.
        }
        cache->slots[slot]=(uint8_t)cache->used;
    }
    NativeBlock *b=&cache->blocks[cache->slots[slot]-1];
    if (b->n>left) return 0;
    for (unsigned i=0;i<b->n;i++) {
        uint32_t word;
        if (ppu_read32(c,c->pc+4*i,&word) || word!=b->guest[i]) return 0;
    }
    if (b->run) b->run(c->gpr);
    else {
        for (unsigned i=0;i<b->n;i++) {
            const Alu *op=b->ops+i;
            execute_alu(c,op);
        }
        cache->decoded_steps+=b->n;
    }
    c->pc+=4*b->n;
    c->steps+=b->n;
    return b->n;
}
#endif
static void release_cache(NativeCache *cache) {
    for (unsigned i=0;i<cache->used;i++) {
#ifdef NATIVE_ARM
        NativeBlock *b=cache->blocks+i;
        if (b->created) jitClose(&b->page);
#elif defined(TEST_X64)
        NativeBlock *b=cache->blocks+i;
        if (b->page && b->page!=MAP_FAILED) munmap(b->page,4096);
#endif
    }
    free(cache->words);
    free(cache->blocks);
}
