// SPDX-License-Identifier: MIT
// ARM64 block compiler. Frequent integer, compare, transfer and branch forms are
// emitted inline. Everything else calls the interpreter handler, so any decoded
// block can be compiled. Guest registers live in the Ppu structure between ops.
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "ppu_jit.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SWITCH__) && defined(__aarch64__)
#include <switch.h>
#define JIT_NX 1
#ifdef PS3NX2_KAIHEN
#include <kaihen.h>
#endif
#elif defined(__linux__) && defined(__aarch64__)
#include <sys/mman.h>
#include <unistd.h>
#define JIT_LINUX 1
#endif

struct PpuJit {
    PpuJitInfo info;
    uint32_t *rw;
    uint8_t *rx;
    size_t used,size; // in instructions
#ifdef JIT_NX
    Jit page;
    int created;
#endif
};
static const PpuJitInfo unavailable={.backend="interpreter"};
const PpuJitInfo *ppu_jit_info(const PpuJit *j) { return j?&j->info:&unavailable; }

#if defined(JIT_NX) || defined(JIT_LINUX)
enum { CODE_BYTES=8*1024*1024, BLOCK_ROOM=8192 };

static int transition(PpuJit *j) {
#ifdef JIT_NX
    Result rc=jitTransitionToExecutable(&j->page);
    if (R_FAILED(rc)) { j->info.failure="jitTransitionToExecutable"; j->info.result=rc; return 0; }
#else
    (void)j;
#endif
    return 1;
}
static int publish(PpuJit *j,size_t first,size_t count) {
#ifdef JIT_NX
    if (!j->page.is_executable) return transition(j); // first block, or the unmapping backend
    if (j->page.type==JitType_CodeMemory) {
        armDCacheFlush(j->rw+first,count*4);
        armICacheInvalidate(j->rx+first*4,count*4);
        return 1;
    }
#ifdef PS3NX2_KAIHEN
    // Persistent alias: send only the new bytes instead of the whole buffer.
    KaihenJitRange range={first*4,count*4};
    Result rc=kaihenJitPublishRanges(&j->page,&range,1);
    if (R_FAILED(rc)) { j->info.failure="kaihenJitPublishRanges"; j->info.result=rc; return 0; }
    return 1;
#else
    if (R_FAILED(jitTransitionToWritable(&j->page))) return 0;
    return transition(j);
#endif
#else
    __builtin___clear_cache((char*)(j->rx+4*first),(char*)(j->rx+4*(first+count)));
    return transition(j);
#endif
}
static int writable(PpuJit *j) {
#ifdef JIT_NX
    // Only the unmapping backend hides code while it is written.
    if (j->page.rw_addr==j->page.src_addr) {
        Result rc=jitTransitionToWritable(&j->page);
        if (R_FAILED(rc)) { j->info.failure="jitTransitionToWritable"; j->info.result=rc; return 0; }
    }
#else
    (void)j;
#endif
    return 1;
}
PpuJit *ppu_jit_create(void) {
    PpuJit *j=calloc(1,sizeof *j);
    if (!j) return NULL;
    j->info.backend="arm64";
    j->size=CODE_BYTES/4;
#ifdef JIT_NX
    Result rc=jitCreate(&j->page,CODE_BYTES);
    if (R_FAILED(rc)) {
        j->info.failure=rc==MAKERESULT(Module_Libnx,LibnxError_JitUnavailable)?"jitCreate/JitUnavailable":"jitCreate";
        j->info.result=rc;
        return j; // reported, every compile request falls back
    }
    j->created=1;
    rc=jitTransitionToWritable(&j->page);
    if (R_FAILED(rc)) { j->info.failure="jitTransitionToWritable"; j->info.result=rc; return j; }
    j->rw=jitGetRwAddr(&j->page);
    j->rx=jitGetRxAddr(&j->page);
#else
    // Two views, as on the console: writes never go through the executable one.
    int fd=memfd_create("ppu",0);
    if (fd<0 || ftruncate(fd,CODE_BYTES)) { j->info.failure="memfd"; if (fd>=0) close(fd); return j; }
    void *rw=mmap(NULL,CODE_BYTES,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    void *rx=mmap(NULL,CODE_BYTES,PROT_READ|PROT_EXEC,MAP_SHARED,fd,0);
    close(fd);
    if (rw!=MAP_FAILED) j->rw=rw;
    if (rx!=MAP_FAILED) j->rx=rx;
    if (rw==MAP_FAILED || rx==MAP_FAILED) j->info.failure="mmap";
#endif
    return j;
}
void ppu_jit_destroy(PpuJit *j) {
    if (!j) return;
#ifdef JIT_NX
    if (j->created) jitClose(&j->page);
#else
    if (j->rw) munmap(j->rw,CODE_BYTES);
    if (j->rx) munmap(j->rx,CODE_BYTES);
#endif
    free(j);
}
void ppu_jit_reset(PpuJit *j) { if (j) { j->used=0; ++j->info.resets; } }
int ppu_jit_full(const PpuJit *j) { return j && !j->info.failure && j->size-j->used<BLOCK_ROOM; }

// x19 holds the Ppu. x0-x17 are scratch.
typedef struct { uint32_t *p; } Emit;
#define FIELD(name) ((unsigned)offsetof(Ppu,name))
#define GPR(n) (FIELD(gpr)+8*(n))
static void w(Emit *e,uint32_t v) { *e->p++=v; }
static void ldx(Emit *e,unsigned t,unsigned off) { w(e,0xf9400000u|(off/8)<<10|19<<5|t); }
static void stx(Emit *e,unsigned t,unsigned off) { w(e,0xf9000000u|(off/8)<<10|19<<5|t); }
static void ldw(Emit *e,unsigned t,unsigned off) { w(e,0xb9400000u|(off/4)<<10|19<<5|t); }
static void stw(Emit *e,unsigned t,unsigned off) { w(e,0xb9000000u|(off/4)<<10|19<<5|t); }
static void imm(Emit *e,unsigned d,uint64_t v) {
    if ((int64_t)v<0) {
        w(e,0x92800000u|(uint32_t)(~v&65535)<<5|d);
        for (unsigned i=1;i<4;i++) if ((v>>(16*i)&65535)!=65535) w(e,0xf2800000u|i<<21|(uint32_t)(v>>(16*i)&65535)<<5|d);
    } else {
        w(e,0xd2800000u|(uint32_t)(v&65535)<<5|d);
        for (unsigned i=1;i<4;i++) if (v>>(16*i)&65535) w(e,0xf2800000u|i<<21|(uint32_t)(v>>(16*i)&65535)<<5|d);
    }
}
static void rrr(Emit *e,uint32_t base,unsigned d,unsigned n,unsigned m) { w(e,base|m<<16|n<<5|d); }
enum { A_ADD=0x8b000000,A_SUB=0xcb000000,A_AND=0x8a000000,A_ORR=0xaa000000,A_EOR=0xca000000,
       A_BIC=0x8a200000,A_ORN=0xaa200000,A_EON=0xca200000,A_MUL=0x9b007c00 };
static uint64_t mask(unsigned mb,unsigned me) {
    uint64_t a=UINT64_MAX>>mb,b=UINT64_MAX<<(63-me);
    return mb<=me?a&b:a|b;
}
static void call(Emit *e,const PpuJitOp *op,unsigned index) {
    uintptr_t fn;
    memcpy(&fn,&op->fn,sizeof fn);
    w(e,0xaa1303e0u);               // mov x0,x19
    imm(e,1,op->word);
    imm(e,16,fn);
    w(e,0xd63f0200u);               // blr x16
    w(e,0x34000000u|4<<5);          // cbz w0,+4
    w(e,0x52800001u|index<<13);     // movz w1,#index<<8
    w(e,0x2a010000u);               // orr w0,w0,w1
    w(e,0);                         // b exit, patched by the caller
}
static void compare(Emit *e,unsigned field,int sign) {
    // Flags hold the comparison of guest operands.
    w(e,0x52800083u); w(e,0x52800104u);                       // w3=4, w4=8
    w(e,0x1a800000u|3<<16|(sign?11u:3u)<<12|4<<5|3);          // csel lt/lo
    w(e,0x52800044u); w(e,0x1a800000u|3<<16|4<<5|3);          // w4=2, csel eq
    w(e,0x39400000u|FIELD(so)<<10|19<<5|5); w(e,0x2a050063u); // so
    ldw(e,6,FIELD(cr));
    unsigned lsb=28-4*field;
    w(e,0x33000000u|((32-lsb)&31)<<16|3<<10|3<<5|6);          // bfi
    stw(e,6,FIELD(cr));
}
// Inline guest transfer. Leaves through slow[] when the page is absent, the span
// crosses a page, a reservation is live or the store hits predecoded code.
static unsigned address(Emit *e,unsigned bytes,int store,uint32_t **slow) {
    unsigned n=0;
    _Static_assert(offsetof(GuestMap,page)==0,"page table first");
    if (store) { ldw(e,3,FIELD(reserved_bytes)); slow[n++]=e->p; w(e,0x35000003u); }
    ldx(e,2,FIELD(map));
    w(e,0x53107c23u);               // lsr w3,w1,#16
    w(e,0xf8637844u);               // ldr x4,[x2,x3,lsl #3]
    slow[n++]=e->p; w(e,0xb4000004u);
    w(e,0x12003c25u);               // and w5,w1,#0xffff
    if (bytes>1) {
        imm(e,6,65536-bytes);
        w(e,0x6b0600bfu);           // cmp w5,w6
        slow[n++]=e->p; w(e,0x54000008u); // b.hi
    }
    if (store) {
        imm(e,6,offsetof(GuestMap,code));
        w(e,0xf8666846u);           // ldr x6,[x2,x6]
        w(e,0x530c7c27u);           // lsr w7,w1,#12
        w(e,0x386768c7u);           // ldrb w7,[x6,x7]
        slow[n++]=e->p; w(e,0x35000007u);
        if (bytes>1) {
            w(e,0x11000000u|(bytes-1)<<10|1<<5|7);
            w(e,0x530c7ce7u);
            w(e,0x386768c7u);
            slow[n++]=e->p; w(e,0x35000007u);
        }
    }
    return n;
}
static void aim(uint32_t *at,const uint32_t *to) {
    int32_t d=(int32_t)(to-at);
    if ((*at>>26)==5 || !*at) *at=0x14000000u|((uint32_t)d&0x3ffffff);
    else *at|=((uint32_t)d&0x7ffff)<<5;
}
static int transfer(Emit *e,const PpuJitOp *op,unsigned index,uint32_t **exits,unsigned *exit_count) {
    uint32_t v=op->word;
    unsigned m=v>>26,t=(v>>21)&31,a=(v>>16)&31,b=(v>>11)&31,bytes,store,update=0,sign=0,fp=0;
    int64_t disp=(int16_t)v;
    int indexed=m==31;
    if (m>=32 && m<=45) {
        static const uint8_t size[]={4,1,4,1,2,2,2};
        bytes=size[(m-32)/2]; store=(m&4)!=0; update=m&1; sign=(m&~1u)==42;
    } else if (m==50 || m==54) { bytes=8; store=m==54; fp=1; }
    else if (m==58 || m==62) { bytes=(v&3)==2?4:8; store=m==62; update=(v&3)==1; sign=(v&3)==2; disp&=~INT64_C(3); }
    else if (indexed) switch ((v>>1)&1023) {
        case 23: bytes=4; store=0; break;
        case 21: bytes=8; store=0; break;
        case 87: bytes=1; store=0; break;
        case 279: bytes=2; store=0; break;
        case 151: bytes=4; store=1; break;
        case 149: bytes=8; store=1; break;
        case 215: bytes=1; store=1; break;
        case 407: bytes=2; store=1; break;
        default: return 0;
    } else return 0;
    if (update && (!a || (!store && a==t))) return 0;
    if (a) ldx(e,1,GPR(a)); else imm(e,1,0);
    if (indexed) { ldx(e,2,GPR(b)); rrr(e,A_ADD,1,1,2); }
    else if (disp) { imm(e,2,(uint64_t)disp); rrr(e,A_ADD,1,1,2); }
    uint32_t *slow[8];
    unsigned slots=address(e,bytes,(int)store,slow),reg=fp?FIELD(fpr)+8*t:GPR(t);
    unsigned size=bytes==8?3:bytes==4?2:bytes==2?1:0;
    if (store) {
        ldx(e,8,reg);
        if (bytes==8) w(e,0xdac00d08u); else if (bytes==4) w(e,0x5ac00908u); else if (bytes==2) w(e,0x5ac00508u);
        w(e,0x38256888u|size<<30);  // str w8,[x4,x5]
    } else {
        w(e,0x38656888u|size<<30);  // ldr w8,[x4,x5]
        if (bytes==8) w(e,0xdac00d08u); else if (bytes==4) w(e,0x5ac00908u); else if (bytes==2) w(e,0x5ac00508u);
        if (sign) w(e,bytes==4?0x93407d08u:0x93403d08u);
        stx(e,8,reg);
    }
    if (update) stx(e,1,GPR(a));
    uint32_t *done=e->p; w(e,0x14000000u);
    for (unsigned i=0;i<slots;i++) aim(slow[i],e->p);
    call(e,op,index);
    exits[(*exit_count)++]=e->p-1;
    aim(done,e->p);
    return 1;
}
static int integer(Emit *e,uint32_t v) {
    unsigned m=v>>26,t=(v>>21)&31,a=(v>>16)&31,b=(v>>11)&31;
    uint64_t si=(uint64_t)(int64_t)(int16_t)v,ui=v&65535;
    switch (m) {
    case 14: case 15: {
        uint64_t k=m==15?si<<16:si;
        imm(e,2,k);
        if (a) { ldx(e,1,GPR(a)); rrr(e,A_ADD,2,1,2); }
        stx(e,2,GPR(t)); return 1;
    }
    case 7: ldx(e,1,GPR(a)); imm(e,2,si); rrr(e,A_MUL,1,1,2); stx(e,1,GPR(t)); return 1;
    case 24: case 25: case 26: case 27:
        ldx(e,1,GPR(t));
        if (ui) { imm(e,2,m&1?ui<<16:ui); rrr(e,m>=26?A_EOR:A_ORR,1,1,2); }
        stx(e,1,GPR(a)); return 1;
    case 10: case 11:
        ldx(e,1,GPR(a)); imm(e,2,m==10?ui:si);
        w(e,(t&1?0xeb00001fu:0x6b00001fu)|2<<16|1<<5);
        compare(e,t>>2,m==11); return 1;
    case 21: case 30: {
        if (v&1) return 0;
        unsigned sh=b,mb,me;
        ldx(e,1,GPR(t));
        if (m==21) {
            w(e,0x2a0103e1u);       // mov w1,w1
            w(e,0xaa018021u);       // orr x1,x1,x1,lsl #32
            mb=32+((v>>6)&31); me=32+((v>>1)&31);
        } else {
            unsigned xo=(v>>2)&7;
            if (xo>2) { return 0; }
            sh|=(v&2)<<4;
            unsigned k=((v>>6)&31)|(v&32);
            mb=xo==1?0:k; me=xo==0?63:xo==1?k:63-sh;
        }
        if (sh) w(e,0x93c10021u|(64-sh)<<10); // ror x1,x1,#64-sh
        uint64_t k=mask(mb,me);
        if (k==UINT32_MAX) w(e,0x2a0103e1u);
        else if (k!=UINT64_MAX) { imm(e,2,k); rrr(e,A_AND,1,1,2); }
        stx(e,1,GPR(a)); return 1;
    }
    case 31: break;
    default: return 0;
    }
    if ((v&2047)==0 || (v&2047)==64) {
        ldx(e,1,GPR(a)); ldx(e,2,GPR(b));
        w(e,(t&1?0xeb00001fu:0x6b00001fu)|2<<16|1<<5);
        compare(e,t>>2,!(v&64)); return 1;
    }
    uint32_t op;
    switch (v&2047) {
    case 266<<1: op=A_ADD; goto arithmetic;
    case 233<<1: op=A_MUL; goto arithmetic;
    case 40<<1: ldx(e,1,GPR(b)); ldx(e,2,GPR(a)); rrr(e,A_SUB,1,1,2); stx(e,1,GPR(t)); return 1;
    case 235<<1: ldx(e,1,GPR(a)); ldx(e,2,GPR(b)); w(e,0x9b227c21u); stx(e,1,GPR(t)); return 1; // smull
    case 104<<1: ldx(e,1,GPR(a)); w(e,0xcb0103e1u); stx(e,1,GPR(t)); return 1;
    case 28<<1: op=A_AND; goto logic;
    case 444<<1: op=A_ORR; goto logic;
    case 316<<1: op=A_EOR; goto logic;
    case 60<<1: op=A_BIC; goto logic;
    case 412<<1: op=A_ORN; goto logic;
    case 284<<1: op=A_EON; goto logic;
    case 124<<1: ldx(e,1,GPR(t)); ldx(e,2,GPR(b)); rrr(e,A_ORR,1,1,2); w(e,0xaa2103e1u); stx(e,1,GPR(a)); return 1;
    case 954<<1: ldx(e,1,GPR(t)); w(e,0x93401c21u); stx(e,1,GPR(a)); return 1;
    case 922<<1: ldx(e,1,GPR(t)); w(e,0x93403c21u); stx(e,1,GPR(a)); return 1;
    case 986<<1: ldx(e,1,GPR(t)); w(e,0x93407c21u); stx(e,1,GPR(a)); return 1;
    case 339<<1: case 467<<1: {
        if (b || (a!=8 && a!=9)) return 0;
        unsigned spr=a==8?FIELD(lr):FIELD(ctr);
        if ((v&2047)==339<<1) { ldx(e,1,spr); stx(e,1,GPR(t)); } else { ldx(e,1,GPR(t)); stx(e,1,spr); }
        return 1;
    }
    default: return 0;
    }
arithmetic:
    ldx(e,1,GPR(a)); ldx(e,2,GPR(b)); rrr(e,op,1,1,2); stx(e,1,GPR(t)); return 1;
logic:
    ldx(e,1,GPR(t));
    if (op!=A_ORR || t!=b) { ldx(e,2,GPR(b)); rrr(e,op,1,1,2); }
    stx(e,1,GPR(a)); return 1;
}
static int branch(Emit *e,uint32_t v,uint32_t pc) {
    unsigned m=v>>26,bo=(v>>21)&31,bi=(v>>16)&31;
    uint32_t to;
    if (m==18) {
        to=(uint32_t)((int32_t)(v<<6)>>6)&~3u;
        if (v&1) { imm(e,1,pc+4); stx(e,1,FIELD(lr)); }
        imm(e,1,v&2?to:pc+to); stw(e,1,FIELD(pc)); return 1;
    }
    if (m!=16) return 0;
    to=(uint32_t)(int32_t)(int16_t)v&~3u;
    if (!(v&2)) to+=pc;
    if (v&1) { imm(e,1,pc+4); stx(e,1,FIELD(lr)); }
    uint32_t *miss[2];
    unsigned n=0;
    if (!(bo&4)) {
        ldx(e,1,FIELD(ctr)); w(e,0xd1000421u); stx(e,1,FIELD(ctr));
        miss[n++]=e->p; w(e,bo&2?0xb5000001u:0xb4000001u);
    }
    if (!(bo&16)) {
        ldw(e,1,FIELD(cr));
        w(e,0x53000000u|(31-bi)<<16|(31-bi)<<10|1<<5|1); // ubfx w1,w1,#bit,#1
        miss[n++]=e->p; w(e,bo&8?0x34000001u:0x35000001u);
    }
    imm(e,1,to);
    uint32_t *done=e->p; w(e,0x14000000u);
    for (unsigned i=0;i<n;i++) aim(miss[i],e->p);
    imm(e,1,pc+4);
    aim(done,e->p);
    stw(e,1,FIELD(pc));
    return 1;
}
static void advance(Emit *e,unsigned n) { ldx(e,1,FIELD(steps)); w(e,0x91000021u|n<<10); stx(e,1,FIELD(steps)); }

PpuNative ppu_jit_compile(PpuJit *j,uint32_t pc,const PpuJitOp *ops,unsigned count,int control) {
    if (!j || j->info.failure || !j->rw || j->size-j->used<BLOCK_ROOM || !writable(j)) return NULL;
    uint32_t *exits[65];
    unsigned exit_count=0,body=count-(unsigned)control;
    size_t first=j->used;
    Emit code={j->rw+first},*e=&code;
    w(e,0xd503245fu);               // bti c
    w(e,0xa9bf7bf3u);               // stp x19,x30,[sp,#-16]!
    w(e,0xaa0003f3u);               // mov x19,x0
    for (unsigned i=0;i<body;i++) {
        if (integer(e,ops[i].word) || transfer(e,ops+i,i,exits,&exit_count)) { ++j->info.inlined; continue; }
        call(e,ops+i,i);
        exits[exit_count++]=e->p-1;
        ++j->info.called;
    }
    if (body) advance(e,body);
    uint32_t at=pc+4*body;
    if (!control) { imm(e,1,at); stw(e,1,FIELD(pc)); }
    else if (branch(e,ops[body].word,at)) { advance(e,1); ++j->info.inlined; }
    else {
        imm(e,1,at); stw(e,1,FIELD(pc));
        call(e,ops+body,body);
        exits[exit_count++]=e->p-1;
        advance(e,1);
        ++j->info.called;
    }
    w(e,0x52800000u);               // mov w0,#0
    for (unsigned i=0;i<exit_count;i++) aim(exits[i],e->p);
    w(e,0xa8c17bf3u);               // ldp x19,x30,[sp],#16
    w(e,0xd65f03c0u);
    size_t words=(size_t)(e->p-(j->rw+first));
    if (!publish(j,first,words)) return NULL;
    j->used+=words;
    j->info.bytes=4*j->used;
    ++j->info.blocks;
    void *entry=j->rx+4*first;
    PpuNative fn;
    memcpy(&fn,&entry,sizeof fn);
    return fn;
}
#else
PpuJit *ppu_jit_create(void) { return NULL; }
void ppu_jit_destroy(PpuJit *j) { free(j); }
void ppu_jit_reset(PpuJit *j) { (void)j; }
int ppu_jit_full(const PpuJit *j) { (void)j; return 0; }
PpuNative ppu_jit_compile(PpuJit *j,uint32_t pc,const PpuJitOp *ops,unsigned count,int control) {
    (void)j; (void)pc; (void)ops; (void)count; (void)control;
    return NULL;
}
#endif
