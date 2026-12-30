// SPDX-License-Identifier: MIT
// SPU to ARM64 NEON recompiler. SPU registers used by a block are cached in
// vector registers and written back lazily. Opcodes without an encoder call the
// interpreter handler, and those are counted apart from translated ones.
#include "spu_jit.h"
#include "host_lock.h"
#include "jit_memory.h"
#include "arm64.inc"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum { CODE_BYTES=8*1024*1024, BLOCK_ROOM=32768, SHARED=8192 };
typedef struct { uint32_t pc,count; uint32_t *words; void *native; } SharedBlock;
typedef struct { uint8_t rotate[16][16],left[32][16],right[32][16],insert[4][16][16]; } SpuTables;
typedef uint32_t (*SpuEnter)(Spu *,void *,SpuEntryPoint *,int64_t *,const SpuTables *,uint32_t *);
struct SpuJit {
    HostLock lock;
    SpuJitInfo info;
    CodeBuffer code;
    size_t base; // instructions taken by the shared stubs
    uint8_t *leave,*dispatch;
    SpuEnter enter;
    unsigned generation;
    SharedBlock shared[SHARED];
    SpuTables tables;
};
static const SpuJitInfo unavailable={.backend="interpreter"};
const SpuJitInfo *spu_jit_info(const SpuJit *j) { return j?&j->info:&unavailable; }
unsigned spu_jit_generation(const SpuJit *j) { return j?j->generation:0; }
int spu_jit_full(const SpuJit *j) { return j && !j->code.failure && j->code.size-j->code.used<BLOCK_ROOM/4+1024; }

// x19 Spu, x20 tables, x21 local store, x22 budget, x23 entry points, x24 code
// versions, x25 translated instruction counter. v0-v3 are scratch, v4-v7 and
// v16-v31 cache SPU registers. v8-v15 stay untouched for the C caller.
#define OFF(name) ((unsigned)offsetof(Spu,name))
#define REG(n) (OFF(r)+16*(n))
static void ldq(Emit *e,unsigned t,unsigned n,unsigned off) { w(e,0x3dc00000u|(off/16)<<10|n<<5|t); }
static void stq(Emit *e,unsigned t,unsigned n,unsigned off) { w(e,0x3d800000u|(off/16)<<10|n<<5|t); }
static void ldw(Emit *e,unsigned t,unsigned off) { w(e,0xb9400000u|(off/4)<<10|19<<5|t); }
static void stw(Emit *e,unsigned t,unsigned off) { w(e,0xb9000000u|(off/4)<<10|19<<5|t); }

enum { CACHED=20 };
static const uint8_t host[CACHED]={4,5,6,7,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31};
typedef struct { int16_t reg[CACHED]; uint32_t dirty; } Map;
typedef struct { uint32_t *from,*back; Map map; uint32_t word; SpuFn fn; uint16_t index; uint8_t kind,skip; } Stub;
enum { STUB_FAIL, STUB_TOUCH, STUB_FLOAT };
typedef struct {
    Emit *e;
    Map map;
    uint32_t used[CACHED],clock,pinned;
    uint32_t constant[128];
    uint8_t known[128]; // every word holds constant[]
    Stub stub[6*SPU_BLOCK]; // a loop holds two copies of the block
    unsigned stubs,index,count;
    uint32_t pc;
    uint8_t inlined[SPU_BLOCK+1]; // by instruction, for blocks left half way
} Block;
static void spill(Emit *e,const Map *m) { for (unsigned i=0;i<CACHED;i++) if (m->dirty>>i&1) stq(e,host[i],19,REG((unsigned)m->reg[i])); }
static void forget(Block *b) { for (unsigned i=0;i<CACHED;i++) b->map.reg[i]=-1; b->map.dirty=0; }
static unsigned slot(Block *b,unsigned r,int load) {
    int victim=-1;
    for (unsigned i=0;i<CACHED;i++) if (b->map.reg[i]==(int)r) { b->used[i]=++b->clock; b->pinned|=1u<<i; return i; }
    for (unsigned i=0;i<CACHED;i++) {
        if (b->pinned>>i&1) continue;
        if (b->map.reg[i]<0) { victim=(int)i; break; }
        if (victim<0 || b->used[i]<b->used[victim]) victim=(int)i;
    }
    unsigned v=(unsigned)victim;
    if (b->map.dirty>>v&1) stq(b->e,host[v],19,REG((unsigned)b->map.reg[v]));
    b->map.dirty&=~(1u<<v);
    b->map.reg[v]=(int16_t)r;
    b->used[v]=++b->clock;
    b->pinned|=1u<<v;
    if (load) ldq(b->e,host[v],19,REG(r));
    return v;
}
static unsigned use(Block *b,unsigned r) { return host[slot(b,r,1)]; }
static unsigned def(Block *b,unsigned r) { unsigned v=slot(b,r,0); b->map.dirty|=1u<<v; b->known[r]=0; return host[v]; }
static Stub *stub(Block *b,uint32_t *from,unsigned kind) {
    Stub *s=b->stub+b->stubs++;
    *s=(Stub){.from=from,.map=b->map,.index=(uint16_t)b->index,.kind=(uint8_t)kind};
    return s;
}
static void invoke(Emit *e,uintptr_t fn) { imm(e,16,fn); w(e,0xd63f0200u); }
static void handler(Emit *e,SpuFn f,uint32_t word) {
    uintptr_t fn;
    memcpy(&fn,&f,sizeof fn);
    w(e,0xaa1303e0u);       // mov x0,x19
    imm(e,1,word);
    invoke(e,fn);
}
static void word0(Block *b,unsigned x,unsigned r) { // preferred slot into a general register
    for (unsigned i=0;i<CACHED;i++) if (b->map.reg[i]==(int)r) { rr(b->e,0x1e260000u,x,host[i]); return; }
    ldw(b->e,x,REG(r));
}
static void quad(Emit *e,unsigned d,uint32_t a,uint32_t x,uint32_t y,uint32_t z) {
    if (a==x && x==y && y==z) { vsplat(e,d,a); return; }
    imm(e,17,(uint64_t)x<<32|a); w(e,0x9e670220u|d);           // fmov d,x17
    if (((uint64_t)z<<32|y)) imm(e,17,(uint64_t)z<<32|y); else w(e,0xd2800011u);
    w(e,0x4e181e20u|d);                                       // ins v.d[1],x17
}
#define RT (op&127)
#define RA ((op>>7)&127)
#define RB ((op>>14)&127)
#define RT4 ((op>>21)&127)
#define I7 ((op>>14)&127)
#define SI10 ((uint32_t)((int32_t)(op<<8)>>22))
#define I16 ((op>>7)&0xffff)

static void out(Block *b,unsigned r,unsigned v) { unsigned d=def(b,r); vmov(b->e,d,v); }
static int bin(Block *b,uint32_t op,uint32_t v,int swap) {
    unsigned a=use(b,RA),c=use(b,RB),d=def(b,RT);
    rrr(b->e,v,d,swap?c:a,swap?a:c);
    return 1;
}
static int with_imm(Block *b,uint32_t op,uint32_t v,uint32_t k,int swap) {
    unsigned a=use(b,RA),d;
    vsplat(b->e,1,k);
    d=def(b,RT);
    rrr(b->e,v,d,swap?1:a,swap?a:1);
    return 1;
}
static uint32_t splat16(uint32_t v) { return (v&65535)*0x10001u; }
static uint32_t splat8(uint32_t v) { return (v&255)*0x01010101u; }
// Variable shifts: mode 0 rotate, 1 left, 2 right logical, 3 right arithmetic.
static int shift(Block *b,uint32_t op,unsigned size,int mode) {
    Emit *e=b->e;
    unsigned a=use(b,RA),c=use(b,RB),bits=8u<<size;
    uint32_t m=mode?2*bits-1:bits-1;
    vsplat(e,1,size==2?m:splat16(m));
    if (mode>=2) { rr(e,V3(V_NEG,size),2,c); rrr(e,V_AND,1,2,1); rr(e,V3(V_NEG,size),1,1); }
    else rrr(e,V_AND,1,c,1);
    if (!mode) {
        vsplat(e,2,size==2?bits:splat16(bits));
        rrr(e,V3(V_SUB,size),2,1,2);
        rrr(e,V3(V_USHL,size),1,a,1); rrr(e,V3(V_USHL,size),2,a,2);
        unsigned d=def(b,RT);
        rrr(e,V_ORR,d,1,2);
    } else { unsigned d=def(b,RT); rrr(e,V3(mode==3?V_SSHL:V_USHL,size),d,a,1); }
    return 1;
}
static int shift_imm(Block *b,uint32_t op,unsigned size,int mode) {
    Emit *e=b->e;
    unsigned a=use(b,RA),bits=8u<<size,n=mode>=2?0u-I7:I7,d;
    n&=mode?2*bits-1:bits-1;
    if (!n) { out(b,RT,a); return 1; }
    if (n>=bits && mode!=3) { d=def(b,RT); vsplat(e,d,0); return 1; }
    if (n>=bits) n=bits-1;
    if (mode==0) { vushr(e,size,1,a,bits-n); vsli(e,size,1,a,n); out(b,RT,1); return 1; }
    d=def(b,RT);
    if (mode==1) vshl(e,size,d,a,n); else if (mode==2) vushr(e,size,d,a,n); else vsshr(e,size,d,a,n);
    return 1;
}
static void low16(Emit *e,unsigned d,unsigned n,int sign) { vshl(e,2,d,n,16); if (sign) vsshr(e,2,d,d,16); else vushr(e,2,d,d,16); }
static void high16(Emit *e,unsigned d,unsigned n,int sign) { if (sign) vsshr(e,2,d,n,16); else vushr(e,2,d,n,16); }
static int multiply(Block *b,uint32_t op,int high,int sign,int post) { // post: 1 add rt, 2 >>16
    Emit *e=b->e;
    unsigned a=use(b,RA),c=use(b,RB);
    if (high) { high16(e,0,a,sign); high16(e,1,c,sign); } else { low16(e,0,a,sign); low16(e,1,c,sign); }
    rrr(e,V3(V_MUL,2),0,0,1);
    if (post==1) { unsigned t=use(b,RT),d=def(b,RT); rrr(e,V3(V_ADD,2),d,t,0); }
    else if (post==2) { unsigned d=def(b,RT); vsshr(e,2,d,0,16); }
    else out(b,RT,0);
    return 1;
}
static int quad_bytes(Block *b,uint32_t op,unsigned table,int by) { // by: 0 register, 1 register/8, 2 immediate
    Emit *e=b->e;
    unsigned mask=table?31:15,at=table==0?offsetof(SpuTables,rotate):table==1?offsetof(SpuTables,left):offsetof(SpuTables,right);
    if (by==2) {
        unsigned n=(table==2?0u-I7:I7)&mask,a=use(b,RA);
        if (!n) { out(b,RT,a); return 1; }
        if (!table && !(n&3)) { unsigned d=def(b,RT); vext(e,d,a,a,n); return 1; }
        ldq(e,1,20,at+16*n);
    } else {
        word0(b,1,RB);
        if (by==1) w(e,0x53037c21u);            // lsr w1,w1,#3
        if (table==2) w(e,0x4b0103e1u);         // neg w1,w1
        w(e,0x12000000u|(mask==31?4u:3u)<<10|1<<5|1); // and w1,w1,#mask
        w(e,0x91000000u|at<<10|20<<5|2);        // add x2,x20,#at
        w(e,0x8b011042u);                       // add x2,x2,x1,lsl #4
        ldq(e,1,2,0);
    }
    unsigned a=use(b,RA),d=def(b,RT);
    rrr(e,V_TBL1,d,a,1);
    return 1;
}
static int quad_bits(Block *b,uint32_t op,int mode,int immediate) { // 0 rotate, 1 left, 2 right
    Emit *e=b->e;
    if (immediate) {
        unsigned n=(mode==2?0u-I7:I7)&7,a=use(b,RA);
        if (!n) { out(b,RT,a); return 1; }
        if (mode) vsplat(e,1,0);
        if (mode==2) vext(e,1,1,a,12); else vext(e,1,a,mode?1:a,4);
        if (mode==2) { vushr(e,2,2,a,n); vsli(e,2,2,1,32-n); }
        else { vshl(e,2,2,a,n); vsri(e,2,2,1,32-n); }
        out(b,RT,2);
        return 1;
    }
    unsigned a=use(b,RA);
    word0(b,1,RB);
    if (mode==2) w(e,0x4b0103e1u);
    w(e,0x12000821u);                           // and w1,w1,#7
    w(e,0x51008022u);                           // sub w2,w1,#32
    if (mode==2) { w(e,0x4b0103e1u); w(e,0x4b0203e2u); }
    if (mode) vsplat(e,0,0);
    if (mode==2) vext(e,0,0,a,12); else vext(e,0,a,mode?0:a,4);
    vdup(e,2,1,1); vdup(e,2,2,2);
    rrr(e,V3(V_USHL,2),1,a,1); rrr(e,V3(V_USHL,2),2,0,2);
    unsigned d=def(b,RT);
    rrr(e,V_ORR,d,1,2);
    return 1;
}
static int insertion(Block *b,uint32_t op,unsigned size,int indexed) {
    Emit *e=b->e;
    word0(b,1,RA);
    if (indexed) { word0(b,2,RB); w(e,0x0b020021u); }
    else if (I7) w(e,0x11000021u|I7<<10);
    w(e,0x12000c21u);                           // and w1,w1,#15
    w(e,0x91000000u|(unsigned)(offsetof(SpuTables,insert)+256*size)<<10|20<<5|2);
    w(e,0x8b011042u);
    unsigned d=def(b,RT);
    ldq(e,d,2,0);
    return 1;
}
static int memory(Block *b,uint32_t op,int store,int mode) { // mode 0 d, 1 x, 2 absolute, 3 relative
    Emit *e=b->e;
    if (mode>=2) imm(e,1,((mode==3?b->pc+4*b->index:0)+(I16<<2))&0x3fff0);
    else {
        word0(b,1,RA);
        if (mode) { word0(b,2,RB); w(e,0x0b020021u); }
        else if (SI10) {
            int32_t k=(int32_t)SI10*16;
            if (k>0 && k<4096) w(e,0x11000021u|(uint32_t)k<<10);
            else if (k<0 && k>-4096) w(e,0x51000021u|(uint32_t)-k<<10);
            else { imm(e,2,(uint32_t)k); w(e,0x0b020021u); }
        }
        w(e,0x121c3421u);                       // and w1,w1,#0x3fff0
    }
    if (!store) { unsigned d=def(b,RT); w(e,0x3ce16800u|21<<5|d); return 1; }
    unsigned v=use(b,RT);
    w(e,0x3ca16800u|21<<5|v);
    w(e,0x530a7c22u);                           // lsr w2,w1,#10
    w(e,0x386268c0u|2);                         // ldrb w2,[x6,x2]
    stub(b,cbnz(e,2),STUB_TOUCH);
    return 1;
}
// Results whose exponent reaches 254 may have left the ARM range: 255 is an
// ordinary SPU exponent, so those are recomputed by the interpreter.
static int floating(Block *b,uint32_t op,SpuFn fn,int kind) {
    Emit *e=b->e;
    unsigned a=use(b,RA),c=use(b,RB),t=0;
    if (kind>=3) t=use(b,RT);
    switch (kind) {
    case 0: rrr(e,V_FADD,0,a,c); break;
    case 1: rrr(e,V_FSUB,0,a,c); break;
    case 2: rrr(e,V_FMUL,0,a,c); vshl(e,2,1,0,1); rrr(e,V3(V_CMTST,2),1,1,1); rrr(e,V_AND,0,0,1); break; // a product that is zero has no sign
    case 3: vmov(e,0,t); rrr(e,V_FMLA,0,a,c); break;   // a*b+c
    case 4: rr(e,V_FNEG,0,t); rrr(e,V_FMLA,0,a,c); break; // a*b-c
    case 5: vmov(e,0,t); rrr(e,V_FMLS,0,a,c); break;   // c-a*b
    }
    // Fold both halves so that one 64 bit test covers four lanes.
    vsplat(e,1,0x7f000000);
    rrr(e,V_AND,2,0,1); rrr(e,V3(V_CMEQ,2),2,2,1);
    w(e,0x0f0c8400u|2<<5|2);                    // shrn v2.4h,v2.4s,#4 (any set lane stays set)
    w(e,0x9e660042u);                           // fmov x2,d2
    unsigned dst=kind>=3?RT4:RT;
    unsigned before=b->map.dirty,d=def(b,dst);
    Stub *s=stub(b,NULL,STUB_FLOAT);
    s->from=e->p; w(e,0xb5000002u);             // cbnz x2
    vmov(e,d,0);
    s->back=e->p;
    s->fn=fn; s->word=op;
    // The destination may reuse a source register, whose old value must reach memory.
    unsigned i=slot(b,dst,0);
    if (!(before>>i&1)) s->map.dirty&=~(1u<<i);
    return 1;
}
static void order(Emit *e,unsigned d,unsigned n) { // sign magnitude to two's complement, denormals to zero
    vsplat(e,2,0x7f800000);
    rrr(e,V3(V_CMTST,2),2,n,2); rrr(e,V_AND,d,n,2);
    vsshr(e,2,2,d,31); vshl(e,2,d,d,1); vushr(e,2,d,d,1);
    rrr(e,V_EOR,d,d,2); rrr(e,V3(V_SUB,2),d,d,2);
}
static void magnitude(Emit *e,unsigned d,unsigned n) {
    vsplat(e,2,0x7f800000);
    rrr(e,V3(V_CMTST,2),2,n,2); rrr(e,V_AND,d,n,2);
    vshl(e,2,d,d,1);
}
static int compare(Block *b,uint32_t op,int abs,int equal) {
    Emit *e=b->e;
    unsigned a=use(b,RA),c=use(b,RB);
    if (abs) { magnitude(e,0,a); magnitude(e,1,c); } else { order(e,0,a); order(e,1,c); }
    unsigned d=def(b,RT);
    rrr(e,V3(equal?V_CMEQ:abs?V_CMHI:V_CMGT,2),d,0,1);
    return 1;
}
static int shuffle(Block *b,uint32_t op) {
    Emit *e=b->e;
    unsigned a=use(b,RA),c=use(b,RB),m=use(b,RT);
    vmovi8(e,2,0x9f); rrr(e,V_AND,2,m,2);
    vmovi8(e,3,3); rrr(e,V_EOR,3,2,3);
    vmov(e,0,a); vmov(e,1,c);
    rrr(e,V_TBL2,0,0,3);                        // selectors above 127 read as zero
    vmovi8(e,1,0xc0); rrr(e,V3(V_CMHS,0),1,m,1);
    vmovi8(e,2,0xe0); rrr(e,V3(V_CMHS,0),2,m,2);
    vushr(e,0,2,2,1); rrr(e,V_BIC,1,1,2);       // 0xff, or 0x80 from 0xe0 up
    unsigned d=def(b,RT4);
    rrr(e,V_ORR,d,0,1);
    return 1;
}
static void set_mode(Emit *e,int doubles) { // FPCR for double precision, or back to the single precision state
    imm(e,2,doubles?platform_float_mode(0,0):platform_float_mode(1,1));
    w(e,0xd51b4402u);                           // msr fpcr,x2
}
static void rev64w(Emit *e,unsigned d,unsigned n) { rr(e,0x4ea00800u,d,n); } // word order of a double
static void clean_double(Emit *e) { // v0.2d with canonical NaNs, uses v1 and x2
    w(e,0x4e60e401u);                           // fcmeq v1.2d,v0.2d,v0.2d
    imm(e,2,UINT64_C(0x7ff8000000000000)); w(e,0x4e080c42u); // dup v2.2d,x2
    rrr(e,V_BIF,0,2,1);
}
// Rounds to nearest natively. Any other mode in FPSCR goes through the handler.
static int doubles(Block *b,uint32_t op,SpuFn fn,int kind) {
    Emit *e=b->e;
    unsigned a=use(b,RA),c=kind==8 || kind==9?a:use(b,RB),t=kind>=4 && kind<8?use(b,RT):0;
    unsigned before=b->map.dirty,d=def(b,RT);
    Stub *s=stub(b,NULL,STUB_FLOAT);
    s->fn=fn; s->word=op;
    unsigned i=slot(b,RT,0);
    if (!(before>>i&1)) s->map.dirty&=~(1u<<i);
    if (kind==8) { // fesd: words 0 and 2, denormals read as zero
        rrr(e,0x4e801800u,0,a,a);               // uzp1 v0.4s
        w(e,0x0e617800u);                       // fcvtl v0.2d,v0.2s
        clean_double(e); rev64w(e,d,0);
        b->stubs--;                             // never fails
        return 1;
    }
    ldw(e,2,OFF(fpscr));
    w(e,0x72180c5fu);                           // tst w2,#0xf00
    s->from=bcond(e,C_NE);
    set_mode(e,1);
    rev64w(e,1,a);
    if (kind==9) { // frds: words 0 and 2, results below the normal range become zero
        w(e,0x0e616820u);                       // fcvtn v0.2s,v1.2d
        set_mode(e,0);
        w(e,0x0e20e401u);                       // fcmeq v1.2s,v0.2s,v0.2s
        vsplat(e,2,0x7fc00000); rrr(e,0x2ee01c00u,0,2,1); // bif v0.8b
        vsplat(e,2,0x7f800000); rrr(e,V3(V_CMTST,2),1,0,2);
        vsplat(e,2,0x80000000); rrr(e,V_ORR,1,1,2); rrr(e,V_AND,0,0,1);
        w(e,0x2f20a400u|d);                     // ushll d.2d,v0.2s,#0
        s->back=e->p;
        return 1;
    }
    rev64w(e,2,c);
    switch (kind) {
    case 0: w(e,0x4e62d420u); break;            // fadd v0.2d,v1,v2
    case 1: w(e,0x4ee2d420u); break;
    case 2: w(e,0x6e62dc20u); break;
    default: // 4 a*b+t, 5 a*b-t, 6 -(a*b-t), 7 -(a*b+t)
        rev64w(e,0,t);
        if (kind==5 || kind==6) w(e,0x6ee0f800u); // fneg v0.2d
        w(e,0x4e62cc20u);                       // fmla v0.2d,v1,v2
        if (kind>=6) w(e,0x6ee0f800u);
    }
    clean_double(e);
    rev64w(e,d,0);
    set_mode(e,0);
    s->back=e->p;
    return 1;
}
#include "spu_tables.inc"
static int estimate(Block *b,uint32_t op,int root) {
    Emit *e=b->e;
    unsigned a=use(b,RA);
    vmov(e,0,a);
    imm(e,16,(uint64_t)(uintptr_t)(root?spu_frsqest_fraction_lut:spu_frest_fraction_lut));
    imm(e,17,(uint64_t)(uintptr_t)(root?spu_frsqest_exponent_lut:spu_frest_exponent_lut));
    for (unsigned i=0;i<4;i++) {
        umov(e,1,0,i);
        w(e,root?0x53125c22u:0x53125822u);      // ubfx w2,w1,#18,#6 or #5
        w(e,0x53177823u);                       // ubfx w3,w1,#23,#8
        w(e,0xb8625a02u); w(e,0xb8635a23u);     // ldr w2,[x16,w2,uxtw #2]; ldr w3,[x17,w3,uxtw #2]
        w(e,0x2a030042u);
        if (!root) { w(e,0x12010021u); w(e,0x2a010042u); } // keep the sign
        w(e,0x4e001c00u|(8*i+4)<<16|2<<5|0);    // ins v0.s[i],w2
    }
    out(b,RT,0);
    return 1;
}
static int interpolate(Block *b,uint32_t op) { // see s_fi
    Emit *e=b->e;
    unsigned a=use(b,RA),c=use(b,RB);
    vsplat(e,3,0x7ffc00); rrr(e,V_AND,0,c,3); vshl(e,2,0,0,9);
    vsplat(e,3,0x3ff); rrr(e,V_AND,1,c,3);
    vsplat(e,3,0x7ffff); rrr(e,V_AND,3,a,3); rrr(e,V3(V_MUL,2),1,1,3);
    rrr(e,V3(V_CMHI,2),2,1,0); rrr(e,V3(V_SUB,2),0,0,1);
    vsplat(e,1,0xfffffff7u); rrr(e,V3(V_SUB,2),1,1,2); rrr(e,V3(V_USHL,2),0,0,1);
    vsplat(e,1,0x7fffff); rrr(e,V_AND,0,0,1); rrr(e,V_BIC,1,c,1);
    vsplat(e,3,0x7f800000); rrr(e,V3(V_CMTST,2),3,c,3); rrr(e,V_AND,2,2,3);
    vushr(e,2,2,2,31); vshl(e,2,2,2,23); rrr(e,V3(V_SUB,2),1,1,2);
    unsigned d=def(b,RT);
    rrr(e,V_ORR,d,0,1);
    return 1;
}
static void preferred(Block *b,unsigned r,unsigned x) { // word 0 from wx, the rest zero
    unsigned d=def(b,r);
    w(b->e,0x1e270000u|x<<5|d);                 // fmov s,w clears the other lanes
}
static int translate(Block *b,uint32_t op,SpuFn fn) {
    Emit *e=b->e;
    unsigned d;
    b->pinned=0;
    switch (op>>21) {
    case 0x001: case 0x003: case 0x1ac: case 0x201: return 1;
    case 0x1b0: case 0x1b1: { // gather low bits of words or halfwords
        unsigned a=use(b,RA),h=op>>21==0x1b1;
        if (h) { vsplat(e,1,0x10001); quad(e,2,0x70006,0x50004,0x30002,0x10000); } else { vsplat(e,1,1); quad(e,2,3,2,1,0); }
        rrr(e,V_AND,0,a,1); rrr(e,V3(V_USHL,h?1:2),0,0,2);
        w(e,h?0x4e71b800u:0x4eb1b800u);         // addv
        w(e,0x1e260001u);                       // fmov w1,s0
        preferred(b,RT,1); return 1;
    }
    case 0x1b2: {
        unsigned a=use(b,RA);
        vmovi8(e,1,1); quad(e,2,0x07060504,0x03020100,0x07060504,0x03020100);
        rrr(e,V_AND,0,a,1); rrr(e,V3(V_USHL,0),0,0,2);
        vext(e,1,0,0,8);
        w(e,0x0e31b800u); w(e,0x0e31b821u);     // addv b0,v0.8b; addv b1,v1.8b
        w(e,0x1e260001u); w(e,0x1e260022u); w(e,0x2a012041u); // orr w1,w2,w1,lsl #8
        preferred(b,RT,1); return 1;
    }
    case 0x1b4: { word0(b,1,RA); vdup(e,2,0,1); quad(e,1,8,4,2,1); d=def(b,RT); rrr(e,V3(V_CMTST,2),d,0,1); return 1; }
    case 0x1b5: { word0(b,1,RA); vdup(e,1,0,1); quad(e,1,0x800040,0x200010,0x80004,0x20001); d=def(b,RT); rrr(e,V3(V_CMTST,1),d,0,1); return 1; }
    case 0x1b6: {
        word0(b,1,RA);
        vdup(e,0,0,1); w(e,0x53087c21u); vdup(e,0,1,1); // low byte, high byte
        w(e,0x6e080420u);                       // ins v0.d[0],v1.d[0]
        quad(e,1,0x80402010,0x08040201,0x80402010,0x08040201);
        d=def(b,RT); rrr(e,V3(V_CMTST,0),d,0,1); return 1;
    }
    case 0x342: { // carry out of a+b+(t&1)
        unsigned a=use(b,RA),c=use(b,RB),t=use(b,RT);
        vsplat(e,1,1); rrr(e,V_AND,1,t,1); rrr(e,V3(V_ADD,2),0,a,c); rrr(e,V3(V_CMHI,2),2,a,0);
        rrr(e,V3(V_ADD,2),1,0,1); rrr(e,V3(V_CMHI,2),1,0,1); rrr(e,V_ORR,1,1,2);
        d=def(b,RT); vushr(e,2,d,1,31); return 1;
    }
    case 0x343: { // no borrow from b-a-!(t&1)
        unsigned a=use(b,RA),c=use(b,RB),t=use(b,RT);
        vshl(e,2,1,t,31); vsshr(e,2,1,1,31); rrr(e,V3(V_CMEQ,2),2,a,c); rrr(e,V_AND,1,1,2);
        rrr(e,V3(V_CMHI,2),2,c,a); rrr(e,V_ORR,1,1,2);
        d=def(b,RT); vushr(e,2,d,1,31); return 1;
    }
    case 0x1b8: return estimate(b,op,0);
    case 0x1b9: return estimate(b,op,1);
    case 0x3d4: return interpolate(b,op);
    case 0x2cc: return doubles(b,op,fn,0);
    case 0x2cd: return doubles(b,op,fn,1);
    case 0x2ce: return doubles(b,op,fn,2);
    case 0x35c: return doubles(b,op,fn,4);
    case 0x35d: return doubles(b,op,fn,5);
    case 0x35e: return doubles(b,op,fn,6);
    case 0x35f: return doubles(b,op,fn,7);
    case 0x3b8: return doubles(b,op,fn,8);
    case 0x3b9: return doubles(b,op,fn,9);
    case 0x040: return bin(b,op,V3(V_SUB,2),1);
    case 0x0c0: return bin(b,op,V3(V_ADD,2),0);
    case 0x048: return bin(b,op,V3(V_SUB,1),1);
    case 0x0c8: return bin(b,op,V3(V_ADD,1),0);
    case 0x041: if (RA==RB) { out(b,RT,use(b,RA)); return 1; } return bin(b,op,V_ORR,0);
    case 0x0c1: return bin(b,op,V_AND,0);
    case 0x241: return bin(b,op,V_EOR,0);
    case 0x2c1: return bin(b,op,V_BIC,0);
    case 0x2c9: return bin(b,op,V_ORN,0);
    case 0x049: bin(b,op,V_ORR,0); d=def(b,RT); rr(e,V_NOT,d,d); return 1;
    case 0x0c9: bin(b,op,V_AND,0); d=def(b,RT); rr(e,V_NOT,d,d); return 1;
    case 0x249: bin(b,op,V_EOR,0); d=def(b,RT); rr(e,V_NOT,d,d); return 1;
    case 0x042: bin(b,op,V3(V_CMHS,2),1); d=def(b,RT); vushr(e,2,d,d,31); return 1;
    case 0x0c2: { unsigned a=use(b,RA),c=use(b,RB); rrr(e,V3(V_ADD,2),1,a,c); d=def(b,RT); rrr(e,V3(V_CMHI,2),d,a,1); vushr(e,2,d,d,31); return 1; }
    case 0x340: case 0x341: {
        unsigned a=use(b,RA),c=use(b,RB),t=use(b,RT);
        vsplat(e,1,1); rrr(e,V_AND,1,t,1);
        if (op>>21==0x340) rrr(e,V3(V_ADD,2),2,a,c); else { rr(e,V_NOT,2,a); rrr(e,V3(V_ADD,2),2,2,c); }
        d=def(b,RT); rrr(e,V3(V_ADD,2),d,2,1); return 1;
    }
    case 0x053: return bin(b,op,V3(V_UABD,0),0);
    case 0x0d3: return bin(b,op,V3(V_URHADD,0),0);
    case 0x253: {
        unsigned a=use(b,RA),c=use(b,RB);
        rr(e,V3(V_UADDLP,0),0,a); rr(e,V3(V_UADDLP,1),0,0);
        rr(e,V3(V_UADDLP,0),1,c); rr(e,V3(V_UADDLP,1),1,1);
        vsli(e,2,0,1,16); out(b,RT,0); return 1;
    }
    case 0x058: return shift(b,op,2,0);
    case 0x059: return shift(b,op,2,2);
    case 0x05a: return shift(b,op,2,3);
    case 0x05b: return shift(b,op,2,1);
    case 0x05c: return shift(b,op,1,0);
    case 0x05d: return shift(b,op,1,2);
    case 0x05e: return shift(b,op,1,3);
    case 0x05f: return shift(b,op,1,1);
    case 0x078: return shift_imm(b,op,2,0);
    case 0x079: return shift_imm(b,op,2,2);
    case 0x07a: return shift_imm(b,op,2,3);
    case 0x07b: return shift_imm(b,op,2,1);
    case 0x07c: return shift_imm(b,op,1,0);
    case 0x07d: return shift_imm(b,op,1,2);
    case 0x07e: return shift_imm(b,op,1,3);
    case 0x07f: return shift_imm(b,op,1,1);
    case 0x144: return memory(b,op,1,1);
    case 0x1c4: return memory(b,op,0,1);
    case 0x1cc: return quad_bytes(b,op,0,1);
    case 0x1cd: // the count is negated before it is divided by eight
        { word0(b,1,RB); w(e,0x53037c21u); w(e,0x4b0103e1u); w(e,0x12001021u);
          w(e,0x91000000u|(unsigned)offsetof(SpuTables,right)<<10|20<<5|2); w(e,0x8b011042u); ldq(e,1,2,0);
          unsigned a=use(b,RA); d=def(b,RT); rrr(e,V_TBL1,d,a,1); return 1; }
    case 0x1cf: return quad_bytes(b,op,1,1);
    case 0x1dc: return quad_bytes(b,op,0,0);
    case 0x1dd: return quad_bytes(b,op,2,0);
    case 0x1df: return quad_bytes(b,op,1,0);
    case 0x1fc: return quad_bytes(b,op,0,2);
    case 0x1fd: return quad_bytes(b,op,2,2);
    case 0x1ff: return quad_bytes(b,op,1,2);
    case 0x1d8: return quad_bits(b,op,0,0);
    case 0x1d9: return quad_bits(b,op,2,0);
    case 0x1db: return quad_bits(b,op,1,0);
    case 0x1f8: return quad_bits(b,op,0,1);
    case 0x1f9: return quad_bits(b,op,2,1);
    case 0x1fb: return quad_bits(b,op,1,1);
    case 0x1d4: case 0x1d5: case 0x1d6: case 0x1d7: return insertion(b,op,(op>>21)&3,1);
    case 0x1f4: case 0x1f5: case 0x1f6: case 0x1f7: return insertion(b,op,(op>>21)&3,0);
    case 0x1f0: { unsigned a=use(b,RA); vext(e,0,a,a,8); rrr(e,V_ORR,0,0,a); vext(e,1,0,0,4); rrr(e,V_ORR,1,0,1); d=def(b,RT); vsplat(e,d,0); vins(e,d,0,1,0); return 1; }
    case 0x240: return bin(b,op,V3(V_CMGT,2),0);
    case 0x248: return bin(b,op,V3(V_CMGT,1),0);
    case 0x250: return bin(b,op,V3(V_CMGT,0),0);
    case 0x2c0: return bin(b,op,V3(V_CMHI,2),0);
    case 0x2c8: return bin(b,op,V3(V_CMHI,1),0);
    case 0x2d0: return bin(b,op,V3(V_CMHI,0),0);
    case 0x3c0: return bin(b,op,V3(V_CMEQ,2),0);
    case 0x3c8: return bin(b,op,V3(V_CMEQ,1),0);
    case 0x3d0: return bin(b,op,V3(V_CMEQ,0),0);
    case 0x2a5: { unsigned a=use(b,RA); d=def(b,RT); rr(e,V3(V_CLZ,2),d,a); return 1; }
    case 0x2b4: { unsigned a=use(b,RA); d=def(b,RT); rr(e,V_CNT,d,a); return 1; }
    case 0x2b6: { unsigned a=use(b,RA); d=def(b,RT); vshl(e,1,d,a,8); vsshr(e,1,d,d,8); return 1; }
    case 0x2ae: { unsigned a=use(b,RA); d=def(b,RT); vshl(e,2,d,a,16); vsshr(e,2,d,d,16); return 1; }
    case 0x2a6: { unsigned a=use(b,RA); vsshr(e,2,1,a,31); d=def(b,RT); w(e,0x4e806800u|a<<16|1<<5|d); return 1; }
    case 0x3c4: return multiply(b,op,0,1,0);
    case 0x3cc: return multiply(b,op,0,0,0);
    case 0x3c6: return multiply(b,op,1,1,0);
    case 0x3ce: return multiply(b,op,1,0,0);
    case 0x3c7: return multiply(b,op,0,1,2);
    case 0x346: return multiply(b,op,1,1,1);
    case 0x34e: return multiply(b,op,1,0,1);
    case 0x3c5: { unsigned a=use(b,RA),c=use(b,RB); vushr(e,2,0,a,16); rrr(e,V3(V_MUL,2),0,0,c); d=def(b,RT); vshl(e,2,d,0,16); return 1; }
    case 0x2c4: return floating(b,op,fn,0);
    case 0x2c5: return floating(b,op,fn,1);
    case 0x2c6: return floating(b,op,fn,2);
    case 0x2c2: return compare(b,op,0,0);
    case 0x2ca: return compare(b,op,1,0);
    case 0x3c2: return compare(b,op,0,1);
    case 0x3ca: return compare(b,op,1,1);
    case 0x10d: { // MFC parameter writes, see spu_decode
        static const uint16_t at[]={OFF(lsa),OFF(eah),OFF(eal),OFF(size),OFF(tag)};
        unsigned ch=RA;
        if (ch<16 || (ch>20 && ch!=22)) return 0;
        word0(b,1,RT);
        if (ch==19) w(e,0x12003821u);           // and w1,w1,#0x7fff
        stw(e,1,ch==22?OFF(tag_mask):at[ch-16]); return 1;
    }
    }
    switch (op>>22) {
    case 0x1da: case 0x1db: case 0x1d8: case 0x1d9: {
        unsigned scale=(op>>14)&255;
        int bits=op>>22>=0x1da?155-(int)scale:173-(int)scale;
        if (bits<1 || bits>32) return 0;
        uint32_t f=(uint32_t)(64-bits)<<16;
        unsigned a=use(b,RA);
        if (op>>22>=0x1da) { d=def(b,RT); w(e,(op>>22==0x1da?0x4f00e400u:0x6f00e400u)|f|a<<5|d); return 1; }
        vsplat(e,1,0x7f7fffff); vsplat(e,2,0x80000000);
        rrr(e,V_BIC,0,a,2); rrr(e,V3(V_UMIN,2),0,0,1); rrr(e,V_BIT,0,a,2);
        d=def(b,RT); w(e,(op>>22==0x1d8?0x4f00fc00u:0x6f00fc00u)|f|0<<5|d); return 1;
    }
    }
    switch (op>>23) {
    case 0x41: return memory(b,op,1,2);
    case 0x61: return memory(b,op,0,2);
    case 0x47: return memory(b,op,1,3);
    case 0x67: return memory(b,op,0,3);
    case 0x65: { uint32_t q[4]={0,0,0,0}; for (unsigned i=0;i<16;i++) if (I16&(0x8000u>>i)) q[i/4]|=0xffu<<(24-8*(i&3)); d=def(b,RT); quad(e,d,q[0],q[1],q[2],q[3]); return 1; }
    case 0x81: case 0x82: case 0x83: {
        uint32_t v=op>>23==0x81?(uint32_t)(int32_t)(int16_t)I16:op>>23==0x82?I16<<16:splat16(I16);
        d=def(b,RT); vsplat(e,d,v); b->known[RT]=1; b->constant[RT]=v; return 1;
    }
    case 0xc1:
        if (b->known[RT]) { uint32_t v=b->constant[RT]|I16; d=def(b,RT); vsplat(e,d,v); b->known[RT]=1; b->constant[RT]=v; return 1; }
        { unsigned t=use(b,RT); vsplat(e,1,I16); d=def(b,RT); rrr(e,V_ORR,d,t,1); return 1; }
    }
    switch (op>>24) {
    case 0x04: if (!SI10) { out(b,RT,use(b,RA)); return 1; } return with_imm(b,op,V_ORR,SI10,0);
    case 0x05: return with_imm(b,op,V_ORR,splat16(SI10),0);
    case 0x06: return with_imm(b,op,V_ORR,splat8(SI10),0);
    case 0x0c: return with_imm(b,op,V3(V_SUB,2),SI10,1);
    case 0x0d: return with_imm(b,op,V3(V_SUB,1),splat16(SI10),1);
    case 0x14: return with_imm(b,op,V_AND,SI10,0);
    case 0x15: return with_imm(b,op,V_AND,splat16(SI10),0);
    case 0x16: return with_imm(b,op,V_AND,splat8(SI10),0);
    case 0x1c: return with_imm(b,op,V3(V_ADD,2),SI10,0);
    case 0x1d: return with_imm(b,op,V3(V_ADD,1),splat16(SI10),0);
    case 0x24: return memory(b,op,1,0);
    case 0x34: return memory(b,op,0,0);
    case 0x44: return with_imm(b,op,V_EOR,SI10,0);
    case 0x45: return with_imm(b,op,V_EOR,splat16(SI10),0);
    case 0x46: return with_imm(b,op,V_EOR,splat8(SI10),0);
    case 0x4c: return with_imm(b,op,V3(V_CMGT,2),SI10,0);
    case 0x4d: return with_imm(b,op,V3(V_CMGT,1),splat16(SI10),0);
    case 0x4e: return with_imm(b,op,V3(V_CMGT,0),splat8(SI10),0);
    case 0x5c: return with_imm(b,op,V3(V_CMHI,2),SI10,0);
    case 0x5d: return with_imm(b,op,V3(V_CMHI,1),splat16(SI10),0);
    case 0x5e: return with_imm(b,op,V3(V_CMHI,0),splat8(SI10),0);
    case 0x7c: return with_imm(b,op,V3(V_CMEQ,2),SI10,0);
    case 0x7d: return with_imm(b,op,V3(V_CMEQ,1),splat16(SI10),0);
    case 0x7e: return with_imm(b,op,V3(V_CMEQ,0),splat8(SI10),0);
    case 0x74: { unsigned a=use(b,RA); low16(e,0,a,1); vsplat(e,1,SI10); d=def(b,RT); rrr(e,V3(V_MUL,2),d,0,1); return 1; }
    case 0x75: { unsigned a=use(b,RA); low16(e,0,a,0); vsplat(e,1,SI10&65535); d=def(b,RT); rrr(e,V3(V_MUL,2),d,0,1); return 1; }
    }
    switch (op>>25) {
    case 0x08: case 0x09: return 1;
    case 0x21: { uint32_t v=(op>>7)&0x3ffff; d=def(b,RT); vsplat(e,d,v); b->known[RT]=1; b->constant[RT]=v; return 1; }
    }
    switch (op>>28) {
    case 0x8: { unsigned a=use(b,RA),c=use(b,RB),m=use(b,RT); vmov(e,0,m); rrr(e,V_BSL,0,c,a); out(b,RT4,0); return 1; }
    case 0xb: return shuffle(b,op);
    case 0xc: { unsigned a=use(b,RA),c=use(b,RB),t=use(b,RT); low16(e,0,a,1); low16(e,1,c,1); rrr(e,V3(V_MUL,2),0,0,1); d=def(b,RT4); rrr(e,V3(V_ADD,2),d,t,0); return 1; }
    case 0xd: return floating(b,op,fn,5);
    case 0xe: return floating(b,op,fn,3);
    case 0xf: return floating(b,op,fn,4);
    }
    return 0;
}
static void set_pc(Emit *e,uint32_t pc) { imm(e,1,pc&SPU_MASK); stw(e,1,OFF(pc)); }
// Branches resolved natively. Leaves the next pc in w1 and in the Spu.
static int branches(Block *b,uint32_t op,uint32_t at) {
    Emit *e=b->e;
    unsigned x=op>>23,y=op>>21;
    uint32_t next=(at+4)&SPU_MASK,rel=(at+(I16<<2))&SPU_MASK,abs=(I16<<2)&SPU_MASK;
    int link=x==0x62 || x==0x66 || y==0x1a9;
    b->pinned=0;
    if (y>=0x128 && y<=0x12b) {
        if (op&0xc0000) return 0;
        word0(b,3,RT); word0(b,1,RA);
        if (y>=0x12a) w(e,0x12003c63u);         // and w3,w3,#0xffff
        w(e,0x121e3c21u);                     // and w1,w1,#0x3fffc
        imm(e,2,next);
        spill(e,&b->map);
        w(e,0x7100007fu);                       // cmp w3,#0
        w(e,0x1a800000u|2<<16|(y&1?1u:0u)<<12|1<<5|1); // csel w1,w1,w2,ne/eq
        stw(e,1,OFF(pc)); return 1;
    }
    if (y==0x1a8 || y==0x1a9) {
        if (op&0xc0000) return 0;
        word0(b,1,RA); w(e,0x121e3c21u);
    } else if (x!=0x64 && x!=0x60 && x!=0x66 && x!=0x62 && x!=0x40 && x!=0x42 && x!=0x44 && x!=0x46) return 0;
    if (link) { unsigned d=def(b,RT); vsplat(e,0,0); imm(e,2,next); w(e,0x4e041c40u); vmov(e,d,0); } // ins v0.s[0],w2
    if (x==0x40 || x==0x42 || x==0x44 || x==0x46) {
        word0(b,3,RT);
        if (x>=0x44) w(e,0x12003c63u);
        spill(e,&b->map);
        imm(e,1,rel); imm(e,2,next);
        w(e,0x7100007fu);
        w(e,0x1a800000u|2<<16|(x&2?1u:0u)<<12|1<<5|1);
        stw(e,1,OFF(pc)); return 1;
    }
    spill(e,&b->map);
    if (y==0x1a8 || y==0x1a9) stw(e,1,OFF(pc)); else set_pc(e,x==0x64 || x==0x66?rel:abs);
    return 1;
}
static void far(Emit *e,SpuJit *j,const uint8_t *to) { // to is an executable address in this buffer
    uint32_t *at=jump(e);
    aim(at,j->code.rw+(to-j->code.rx)/4);
}
static void stubs(Block *b,SpuJit *j) {
    Emit *e=b->e;
    for (unsigned i=0;i<b->stubs;i++) {
        Stub *s=b->stub+i;
        if (s->kind==STUB_FLOAT) {
            *s->from|=((uint32_t)(e->p-s->from)&0x7ffff)<<5;
            spill(e,&s->map);
            handler(e,s->fn,s->word);
            w(e,0x91000000u|OFF(code)<<10|19<<5|6);
            for (unsigned k=0;k<CACHED;k++) if (s->map.reg[k]>=0) ldq(e,host[k],19,REG((unsigned)s->map.reg[k]));
            aim(jump(e),s->back);
            continue;
        }
        aim(s->from,e->p);
        if (s->kind==STUB_TOUCH) {
            spill(e,&s->map);
            uintptr_t fn;
            void (*touch)(Spu *,uint32_t,uint32_t)=spu_touch;
            memcpy(&fn,&touch,sizeof fn);
            w(e,0xaa1303e0u); w(e,0x52800202u);  // mov x0,x19; mov w2,#16
            invoke(e,fn);
            w(e,0x52800000u|SPU_REDECODE<<5);
        }
        set_pc(e,b->pc+4*s->index);
        w(e,0x910002d6u|(b->count-s->index)<<10); // give back the instructions not executed
        unsigned rest=0;
        for (unsigned i=s->index+1;i<b->count;i++) rest+=b->inlined[i];
        w(e,0xd1000339u|rest<<10);               // sub x25,x25,#rest: counted on entry, not executed
        far(e,j,j->leave);
    }
}
static int prepare(SpuJit *j) {
    for (unsigned n=0;n<32;n++) for (unsigned i=0;i<16;i++) {
        if (n<16) j->tables.rotate[n][i^3]=(uint8_t)(((i+n)&15)^3);
        j->tables.left[n][i^3]=(uint8_t)(i+n<16?(i+n)^3:255);
        j->tables.right[n][i^3]=(uint8_t)(i>=n?(i-n)^3:255);
    }
    for (unsigned size=0;size<4;size++) for (unsigned a=0;a<16;a++) for (unsigned i=0;i<16;i++) {
        unsigned n=1u<<size,at=a&~(n-1);
        j->tables.insert[size][a][i^3]=(uint8_t)(i>=at && i<at+n?(n==1?3:n==2?2:0)+i-at:16+i);
    }
    code_create(&j->code,CODE_BYTES);
    if (j->code.failure || !code_writable(&j->code)) return 0;
    Emit code={j->code.rw},*e=&code;
    // enter(spu, entry, table, left, tables, version)
    w(e,0xd503245fu);
    w(e,0xa9bb7bfdu);                            // stp x29,x30,[sp,#-80]!
    w(e,0xa90153f3u); w(e,0xa9025bf5u); w(e,0xa90363f7u); w(e,0xa9046bf9u); // x19-x26
    w(e,0xaa0003f3u); w(e,0xaa0403f4u);          // x19=spu x20=tables
    w(e,0xf9400000u|(OFF(ls)/8)<<10|0<<5|21);
    w(e,0xf9400076u);                            // ldr x22,[x3]
    w(e,0xaa0203f7u); w(e,0xaa0503f8u);          // x23=table x24=version
    w(e,0xd2800019u); w(e,0xaa0303fau);          // x25=0 x26=left
    w(e,0xaa0103f0u); w(e,0xd61f0200u);          // br x16
    j->leave=j->code.rx+4*(e->p-j->code.rw);
    w(e,0xa9006756u);                            // stp x22,x25,[x26]
    w(e,0xa94153f3u); w(e,0xa9425bf5u); w(e,0xa94363f7u); w(e,0xa9446bf9u);
    w(e,0xa8c57bfdu); w(e,0xd65f03c0u);
    // Next block with its pc in w1, straight from native code when it is ready.
    j->dispatch=j->code.rx+4*(e->p-j->code.rw);
    w(e,0x53023022u);                            // ubfx w2,w1,#2,#11
    w(e,0x8b2252e2u);                            // add x2,x23,w2,uxtw #4
    w(e,0x29401043u);                            // ldp w3,w4,[x2]
    w(e,0x6b01007fu); uint32_t *miss=bcond(e,C_NE);
    w(e,0x530a7c25u); w(e,0xb8657b05u);          // ldr w5,[x24,x5,lsl #2]
    w(e,0x6b05009fu); uint32_t *stale=bcond(e,C_NE);
    w(e,0xf9400450u); w(e,0xd61f0200u);          // ldr x16,[x2,#8]; br x16
    aim(miss,e->p); aim(stale,e->p);
    w(e,0x52800000u);
    far(e,j,j->leave);
    j->base=(size_t)(e->p-j->code.rw);
    if (!code_publish(&j->code,0,j->base)) return 0;
    void *entry=j->code.rx;
    memcpy(&j->enter,&entry,sizeof j->enter);
    j->code.used=j->base;
    return 1;
}
SpuJit *spu_jit_create(void) {
    if (!code_supported()) return NULL;
    SpuJit *j=calloc(1,sizeof *j);
    if (!j) return NULL;
    j->info.backend="arm64";
    j->generation=1;
    prepare(j);
    j->info.failure=j->code.failure;
    j->info.result=j->code.result;
    return j;
}
void spu_jit_reset(SpuJit *j) {
    if (!j) return;
    for (unsigned i=0;i<SHARED;i++) { free(j->shared[i].words); j->shared[i]=(SharedBlock){0}; }
    j->code.used=j->base;
    ++j->generation;
    ++j->info.resets;
}
void spu_jit_destroy(SpuJit *j) {
    if (!j) return;
    spu_jit_reset(j);
    code_destroy(&j->code);
    free(j);
}
uint32_t spu_jit_enter(SpuJit *j,Spu *s,void *entry,SpuEntryPoint *table,int64_t *left) {
    return j->enter(s,entry,table,left,&j->tables,s->version);
}
int spu_jit_shareable(const SpuJit *j) { return !j || !j->enter || j->code.failure || code_shareable(&j->code); }
static void *compile_block(SpuJit *j,uint32_t pc,const uint32_t *words,const SpuFn *fn,unsigned count,int control);
void *spu_jit_compile(SpuJit *j,uint32_t pc,const uint32_t *words,const SpuFn *fn,unsigned count,int control,uint32_t tag) {
    if (!j) return NULL;
    host_lock(&j->lock,tag);
    void *native=compile_block(j,pc,words,fn,count,control);
    host_unlock(&j->lock);
#ifdef __aarch64__
    __asm__ volatile("isb");
#endif
    return native;
}
static unsigned body_of(Block *b,const uint32_t *words,const SpuFn *fn,unsigned body) {
    Emit *e=b->e;
    unsigned inlined=0;
    for (unsigned i=0;i<body;i++) {
        b->index=i;
        b->inlined[i]=(uint8_t)translate(b,words[i],fn[i]);
        if (b->inlined[i]) { ++inlined; continue; }
        spill(e,&b->map); forget(b);
        memset(b->known,0,sizeof b->known);
        handler(e,fn[i],words[i]);
        w(e,0x91000000u|OFF(code)<<10|19<<5|6);
        stub(b,cbnz(e,0),STUB_FAIL);
    }
    b->index=body;
    return inlined;
}
// A block that branches back to its own start. The code just emitted ran once from
// memory; the copy below starts with its registers in place and stays there.
static void self_loop(Block *b,SpuJit *j,const uint32_t *words,const SpuFn *fn,unsigned body,unsigned inlined) {
    Emit *e=b->e;
    uint32_t op=words[body],x=op>>23,at=b->pc+4*body,*spent;
    uint32_t *leave[2]; Map left[2]; unsigned exits=0;
    int always=x==0x64;
    Map start;
    uint32_t *top=NULL;
    for (unsigned copy=0;copy<2;copy++) {
        b->pinned=0;
        if (!always) {
            word0(b,3,op&127);
            if (x>=0x44) w(e,0x12003c63u);
            left[exits]=b->map;
            leave[exits++]=x&2?cbz(e,3):cbnz(e,3); // brnz continues while the word is not zero
        }
        if (!copy) {
            start=b->map; top=e->p;
            w(e,0xf10002d6u|b->count<<10);
            spent=bcond(e,C_LT);
            w(e,0x91000339u|inlined<<10);
            memset(b->known,0,sizeof b->known);
            body_of(b,words,fn,body);
            continue;
        }
        // Back to the arrangement the copy started with
        for (unsigned i=0;i<CACHED;i++) if (b->map.reg[i]!=start.reg[i]) {
            if (b->map.dirty>>i&1) stq(e,host[i],19,REG((unsigned)b->map.reg[i]));
            b->map.dirty&=~(1u<<i);
        }
        for (unsigned i=0;i<CACHED;i++) if (b->map.reg[i]!=start.reg[i] && start.reg[i]>=0) {
            // It may live in another slot by now, possibly newer than memory
            for (unsigned k=0;k<CACHED;k++) if (b->map.reg[k]==start.reg[i] && b->map.dirty>>k&1) stq(e,host[k],19,REG((unsigned)start.reg[i]));
        }
        for (unsigned i=0;i<CACHED;i++) if (b->map.reg[i]!=start.reg[i] && start.reg[i]>=0) ldq(e,host[i],19,REG((unsigned)start.reg[i]));
        // Registers that are dirty now but clean at the top are written once here.
        for (unsigned i=0;i<CACHED;i++) if (b->map.reg[i]==start.reg[i] && b->map.dirty>>i&1 && !(start.dirty>>i&1)) stq(e,host[i],19,REG((unsigned)start.reg[i]));
        aim(jump(e),top);
    }
    aim(spent,e->p);
    w(e,0x910002d6u|b->count<<10);
    spill(e,&start);
    set_pc(e,b->pc);
    w(e,0x52800000u);
    far(e,j,j->leave);
    for (unsigned i=0;i<exits;i++) { aim(leave[i],e->p); spill(e,&left[i]); set_pc(e,at+4); far(e,j,j->dispatch); }
}
static void *compile_block(SpuJit *j,uint32_t pc,const uint32_t *words,const SpuFn *fn,unsigned count,int control) {
    if (!j || !j->enter || j->code.failure || spu_jit_full(j)) return NULL;
    uint32_t h=pc*2654435761u;
    for (unsigned i=0;i<count;i++) h=(h^words[i])*16777619u;
    h^=h>>15; h*=2246822519u; h^=h>>13;
    // Four places per hash. Two programs that take turns must not push each other's code out.
    SharedBlock *k=NULL;
    for (unsigned way=0;way<4;way++) {
        SharedBlock *at=j->shared+(h+way*97)%SHARED;
        if (!at->native) { if (!k) k=at; continue; }
        if (at->pc==pc && at->count==count && !memcmp(at->words,words,4*count)) { ++j->info.shared; return at->native; }
    }
    if (!k) k=j->shared+(h+(j->info.blocks&3)*97)%SHARED;
    if (!code_writable(&j->code)) return NULL;
    static Block block; // under the lock
    Block *b=&block;
    size_t first=j->code.used;
    Emit code={j->code.rw+first},*e=&code;
    memset(b,0,offsetof(Block,stub));
    b->e=e; b->pc=pc; b->count=count; b->stubs=0; b->index=0; memset(b->inlined,0,sizeof b->inlined);
    forget(b);
    w(e,0xd503249fu);                            // bti j
    w(e,0xf10002d6u|count<<10);                  // subs x22,x22,#count
    uint32_t *spent=bcond(e,C_LT);
    w(e,0x91000000u|OFF(code)<<10|19<<5|6);      // x6=code granules
    uint32_t *counter=e->p; w(e,0);
    unsigned inlined,body=count-(unsigned)control;
    inlined=body_of(b,words,fn,body);
    uint32_t at=pc+4*body,last=control?words[body]:0,kind=last>>23;
    int self=control && (kind==0x64 || kind==0x40 || kind==0x42 || kind==0x44 || kind==0x46) && ((at+((last>>7&0xffff)<<2))&SPU_MASK)==pc && body;
    if (self) { b->inlined[body]=1; ++inlined; self_loop(b,j,words,fn,body,inlined); ++j->info.loops; }
    else if (!control) { spill(e,&b->map); set_pc(e,at); }
    else if (branches(b,words[body],at)) { b->inlined[body]=1; ++inlined; }
    else {
        spill(e,&b->map); forget(b);
        set_pc(e,at);
        handler(e,fn[body],words[body]);
        stub(b,cbnz(e,0),STUB_FAIL);
        ldw(e,1,OFF(pc));
        ldw(e,2,OFF(state));                     // a stopped SPU leaves native code
        w(e,0x7100045fu);
        uint32_t *running=bcond(e,C_EQ);
        w(e,0x52800000u);
        far(e,j,j->leave);
        aim(running,e->p);
    }
    if (!self) far(e,j,j->dispatch);
    *counter=0x91000339u|inlined<<10;            // add x25,x25,#inlined
    aim(spent,e->p);
    w(e,0x910002d6u|count<<10);
    set_pc(e,pc);
    w(e,0x52800000u);
    far(e,j,j->leave);
    stubs(b,j);
    size_t n=(size_t)(e->p-(j->code.rw+first));
    if (!code_publish(&j->code,first,n)) { j->info.failure=j->code.failure; j->info.result=j->code.result; return NULL; }
    j->code.used+=n;
    j->info.bytes=4*j->code.used;
    ++j->info.blocks;
    j->info.inlined+=inlined;
    j->info.called+=count-inlined;
    void *native=j->code.rx+4*first;
    free(k->words);
    *k=(SharedBlock){pc,count,malloc(4*count),native};
    if (k->words) memcpy(k->words,words,4*count); else *k=(SharedBlock){0};
    return native;
}
