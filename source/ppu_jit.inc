// SPDX-License-Identifier: MIT
#include <string.h>
// One immutable native block per guest. Only register/immediate operations:
// no guest addresses, branches or service calls are emitted as native code.
#if defined(__SWITCH__) && defined(__aarch64__)
#include <switch/result.h>
#include <switch/kernel/jit.h>
#define NATIVE_ARM 1
#elif defined(PS3NX2_TEST_JIT) && defined(__linux__) && defined(__x86_64__)
#include <sys/mman.h>
#define TEST_X64 1
#endif

typedef struct {
    uint32_t guest[16],pc;
    unsigned n;
    int attempted;
    void (*run)(uint64_t *);
#ifdef NATIVE_ARM
    Jit page;
    int created;
#elif defined(TEST_X64)
    void *page;
#endif
} NativeBlock;

#if defined(NATIVE_ARM) || defined(TEST_X64)
static void compile_block(NativeBlock *b,Ppu *c) {
    for (unsigned i=0;i<16;i++) {
        uint32_t v;
        if (ppu_read32(c,c->pc+4*i,&v)) break;
        unsigned op=v>>26;
        if (op!=14 && op!=15 && op!=24) break;
        b->guest[i]=v;
        b->n=i+1;
    }
    if (b->n<4) { b->n=0; return; }
    b->pc=c->pc;
    b->attempted=1;
#ifdef NATIVE_ARM
    if (R_FAILED(jitCreate(&b->page,4096))) return;
    b->created=1;
    if (R_FAILED(jitTransitionToWritable(&b->page))) return;
    uint32_t *p=jitGetRwAddr(&b->page);
#else
    b->page=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (b->page==MAP_FAILED) return;
    uint8_t *p=b->page;
#endif
    for (unsigned i=0;i<b->n;i++) {
        uint32_t v=b->guest[i],op=v>>26,rt=(v>>21)&31,ra=(v>>16)&31;
        unsigned src=op==24?rt:ra, dst=op==24?ra:rt;
        int zero=op!=24 && !ra;
        uint32_t imm=v&65535;
        if (op==15) imm<<=16;
        else if (op==14 && (imm&32768)) imm|=0xffff0000u;
#ifdef NATIVE_ARM
        // x0 = GPR base, x1 = source, x2 = sign-extended immediate.
        *p++=zero?0xaa1f03e1u:0xf9400001u|(src<<10);
        *p++=(imm&0x80000000u)?0x92800002u|((~imm&65535)<<5):0xd2800002u|((imm&65535)<<5);
        *p++=0xf2a00002u|((imm>>16)<<5);
        *p++=op==24?0xaa020021u:0x8b020021u;
        *p++=0xf9000001u|(dst<<10);
#else
        if (zero) { *p++=0x31; *p++=0xc0; }
        else {
            *p++=0x48; *p++=0x8b; *p++=0x87;
            uint32_t off=src*8; memcpy(p,&off,4); p+=4;
        }
        *p++=0x48; *p++=op==24?0x0d:0x05;
        memcpy(p,&imm,4); p+=4;
        *p++=0x48; *p++=0x89; *p++=0x87;
        uint32_t off=dst*8; memcpy(p,&off,4); p+=4;
#endif
    }
#ifdef NATIVE_ARM
    *p=0xd65f03c0u;
    if (R_FAILED(jitTransitionToExecutable(&b->page))) return;
    void *entry=jitGetRxAddr(&b->page);
#else
    *p=0xc3;
    if (mprotect(b->page,4096,PROT_READ|PROT_EXEC)) return;
    void *entry=b->page;
#endif
    memcpy(&b->run,&entry,sizeof b->run);
}
static unsigned native_step(NativeBlock *b,Ppu *c,unsigned left) {
    if (!b->attempted) compile_block(b,c);
    if (!b->run || b->pc!=c->pc || b->n>left) return 0;
    for (unsigned i=0;i<b->n;i++) {
        uint32_t word;
        if (ppu_read32(c,c->pc+4*i,&word) || word!=b->guest[i]) return 0;
    }
    b->run(c->gpr);
    c->pc+=4*b->n;
    c->steps+=b->n;
    return b->n;
}
#endif
static void release_block(NativeBlock *b) {
#ifdef NATIVE_ARM
    if (b->created) jitClose(&b->page);
#elif defined(TEST_X64)
    if (b->page && b->page!=MAP_FAILED) munmap(b->page,4096);
#else
    (void)b;
#endif
}
