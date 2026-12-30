// SPDX-License-Identifier: MIT
// PowerPC to ARM64 block compiler. Guest registers used by a block are cached in
// host registers and written back lazily. Integer, floating point, VMX, memory
// and branch forms are translated; the rest call their interpreter handler and
// are counted apart. Blocks continue into each other without returning to C.
#include "ppu_jit.h"
#include "jit_memory.h"
#include "arm64.inc"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum { CODE_BYTES=16*1024*1024, BLOCK_ROOM=65536, REGION_ROOM=1<<18 };
typedef uint32_t (*PpuEnter)(Ppu *,void *,const PpuEntryPoint *,PpuJitContext *);
struct PpuJit {
    PpuJitInfo info;
    CodeBuffer code;
    size_t base;
    uint8_t *leave,*dispatch;
    PpuEnter enter;
};
static const PpuJitInfo unavailable={.backend="interpreter"};
const PpuJitInfo *ppu_jit_info(const PpuJit *j) { return j?&j->info:&unavailable; }
int ppu_jit_full(const PpuJit *j) { return j && !j->code.failure && j->code.size-j->code.used<BLOCK_ROOM; }

// x19 Ppu, x20 guest map, x22 budget, x23 entry points, x24 code page marks,
// x26 context, w27 CR while cached, x29 code page versions.
// x0-x8, x16, x17 and v0-v3 are scratch.
#define FIELD(name) ((unsigned)offsetof(Ppu,name))
// x25 and x30 hold guest registers like the others: nothing survives a call anyway.
enum { GENERAL=11, VECTORS=20, FP=0, VR=32 };
enum { R_LR=32, R_CTR=33, R_COUNT=34, R_WINDOW=64 }; // cached besides the GPRs; host address of a memory window from here on
static const uint8_t general[GENERAL]={9,10,11,12,13,14,15,21,28,25,30};
static const uint8_t vectors[VECTORS]={4,5,6,7,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31};
// Constants stay unmaterialized (konst) until something needs the register.
typedef struct { int8_t x[GENERAL],v[VECTORS]; uint32_t xdirty,vdirty,konst; uint8_t cr,crdirty; int64_t value[GENERAL]; } Map;
enum { STUB_FAIL, STUB_SLOW, STUB_CONTROL };
typedef struct { uint32_t *from[12],*back; Map map; const PpuJitOp *op; uint32_t pc; uint8_t sites,kind,refund,mode; } Stub;
enum { REGION_BLOCKS=48, REGION_OPS=512, STUBS=REGION_OPS+2*REGION_BLOCKS };
typedef struct {
    Emit *e;
    Map map;
    uint32_t used_x[GENERAL],used_v[VECTORS],clock,pin_x,pin_v;
    uint32_t single;             // FPRs known to hold single precision values
    int mode,flags;              // FPCR selection, CR field described by the host flags or -1
    int flags_signed;
    unsigned stubs,index,count,body;
    uint32_t pc;
    const PpuJitOp *ops;
    struct { int32_t low,high; uint8_t store; } window[32];
    struct { int8_t base; int32_t at; } sum[32]; // GPR = base-1 + at since an addi; base 0: unknown
    // Regions: registers with a home keep it in every block, and values stay there across edges.
    int region,defer,lazy;       // defer: CR field that the closing branch consumes from the host flags; lazy: field plus one
    uint8_t live;                // CR fields read later
    int8_t xhome[R_COUNT],vhome[64];
    uint32_t xhomes,vhomes;      // host slots taken by homes
    uint64_t xwritten,vwritten;  // guest registers the region may change
    uint32_t weight; uint32_t xuses[R_COUNT],vuses[64]; int counting,crused,crwritten;
    Stub stub[STUBS];
} Block;

static void ldx(Emit *e,unsigned t,unsigned off) { w(e,0xf9400000u|(off/8)<<10|19<<5|t); }
static void stx(Emit *e,unsigned t,unsigned off) { w(e,0xf9000000u|(off/8)<<10|19<<5|t); }
static void ldw(Emit *e,unsigned t,unsigned off) { w(e,0xb9400000u|(off/4)<<10|19<<5|t); }
static void stw(Emit *e,unsigned t,unsigned off) { w(e,0xb9000000u|(off/4)<<10|19<<5|t); }
static void ldb(Emit *e,unsigned t,unsigned off) { w(e,0x39400000u|off<<10|19<<5|t); }
static void stb(Emit *e,unsigned t,unsigned off) { w(e,0x39000000u|off<<10|19<<5|t); }
static void rev32b(Emit *e,unsigned d,unsigned n) { rr(e,0x6e200800u,d,n); }
static void rev32h(Emit *e,unsigned d,unsigned n) { rr(e,0x6e600800u,d,n); }
static void vload(Emit *e,unsigned host,int r) {
    if (r<VR) { w(e,0xfd400000u|((FIELD(fpr)+8*(unsigned)r)/8)<<10|19<<5|host); return; }
    w(e,0x3dc00000u|((FIELD(vr)+16*(unsigned)(r-VR))/16)<<10|19<<5|host);
    rev32b(e,host,host);
}
static void vstore(Emit *e,unsigned host,int r) { // v3 is scratch at every write back
    if (r<VR) { w(e,0xfd000000u|((FIELD(fpr)+8*(unsigned)r)/8)<<10|19<<5|host); return; }
    rev32b(e,3,host);
    w(e,0x3d800000u|((FIELD(vr)+16*(unsigned)(r-VR))/16)<<10|19<<5|3);
}
static unsigned xat(int r) { return r<32?FIELD(gpr)+8*(unsigned)r:r==R_LR?FIELD(lr):FIELD(ctr); }
static void store_x(Emit *e,const Map *m,unsigned i) {
    if (m->konst>>i&1) { if (!m->value[i]) { stx(e,31,xat(m->x[i])); return; } imm(e,general[i],(uint64_t)m->value[i]); }
    stx(e,general[i],xat(m->x[i]));
}
static void spill(Emit *e,const Map *m) {
    for (unsigned i=0;i<GENERAL;i++) if (m->xdirty>>i&1) store_x(e,m,i);
    for (unsigned i=0;i<VECTORS;i++) if (m->vdirty>>i&1) vstore(e,vectors[i],m->v[i]);
    if (m->crdirty) stw(e,27,FIELD(cr));
}
static void reload(Emit *e,const Map *m) {
    for (unsigned i=0;i<GENERAL;i++) {
        if (m->x[i]>=R_WINDOW) w(e,0xd2800000u|general[i]); // the window is gone: its accesses take the slow path
        else if (m->x[i]>=0 && !(m->konst>>i&1)) ldx(e,general[i],xat(m->x[i]));
    }
    for (unsigned i=0;i<VECTORS;i++) if (m->v[i]>=0) vload(e,vectors[i],m->v[i]);
    if (m->cr) ldw(e,27,FIELD(cr));
}
static void forget(Block *b) {
    memset(b->map.x,-1,sizeof b->map.x); memset(b->map.v,-1,sizeof b->map.v);
    b->map.xdirty=b->map.vdirty=b->map.konst=0; b->map.cr=b->map.crdirty=0;
    b->single=0; b->flags=-1;
    memset(b->sum,0,sizeof b->sum);
}
static void wash(Block *b,unsigned s) { // writes a slot back and frees it
    if (b->map.xdirty>>s&1) store_x(b->e,&b->map,s);
    b->map.xdirty&=~(1u<<s); b->map.konst&=~(1u<<s); b->map.x[s]=-1;
}
static unsigned xslot(Block *b,unsigned r,int load) {
    int k=-1;
    if (b->counting && r<R_COUNT) b->xuses[r]+=b->weight;
    for (unsigned i=0;i<GENERAL;i++) if (b->map.x[i]==(int)r) {
        if (load && b->map.konst>>i&1) imm(b->e,general[i],(uint64_t)b->map.value[i]);
        b->map.konst&=~(1u<<i);
        b->used_x[i]=++b->clock; b->pin_x|=1u<<i; return i;
    }
    if (r<R_COUNT && b->xhome[r]>=0) k=b->xhome[r];
    else for (unsigned i=0;i<GENERAL;i++) {
        if ((b->pin_x|b->xhomes)>>i&1) continue;
        if (b->map.x[i]<0) { k=(int)i; break; }
        if (k<0 || b->used_x[i]<b->used_x[k]) k=(int)i;
    }
    unsigned s=(unsigned)k;
    wash(b,s);
    b->map.x[s]=(int8_t)r; b->used_x[s]=++b->clock; b->pin_x|=1u<<s;
    if (load) ldx(b->e,general[s],xat((int)r));
    return s;
}
static int known(const Block *b,unsigned r,int64_t *v) {
    for (unsigned i=0;i<GENERAL;i++) if (b->map.x[i]==(int)r) { *v=b->map.value[i]; return b->map.konst>>i&1; }
    return 0;
}
static unsigned vslot(Block *b,int r,int load) {
    int k=-1;
    if (b->counting) b->vuses[r]+=b->weight;
    for (unsigned i=0;i<VECTORS;i++) if (b->map.v[i]==r) { b->used_v[i]=++b->clock; b->pin_v|=1u<<i; return i; }
    if (b->vhome[r]>=0) k=b->vhome[r];
    else for (unsigned i=0;i<VECTORS;i++) {
        if ((b->pin_v|b->vhomes)>>i&1) continue;
        if (b->map.v[i]<0) { k=(int)i; break; }
        if (k<0 || b->used_v[i]<b->used_v[k]) k=(int)i;
    }
    unsigned s=(unsigned)k;
    if (b->map.vdirty>>s&1) vstore(b->e,vectors[s],b->map.v[s]);
    b->map.vdirty&=~(1u<<s);
    b->map.v[s]=(int8_t)r; b->used_v[s]=++b->clock; b->pin_v|=1u<<s;
    if (load) vload(b->e,vectors[s],r);
    return s;
}
static unsigned xuse(Block *b,unsigned r) { return general[xslot(b,r,1)]; }
static unsigned xdef(Block *b,unsigned r) {
    unsigned s=xslot(b,r,0);
    b->map.xdirty|=1u<<s; b->xwritten|=UINT64_C(1)<<r;
    if (r<32) {
        for (unsigned i=0;i<GENERAL;i++) if (b->map.x[i]==(int)(R_WINDOW+r)) b->map.x[i]=-1;
        b->sum[r].base=0;
        for (unsigned i=0;i<32;i++) if (b->sum[i].base==(int)r+1) b->sum[i].base=0;
    }
    return general[s];
}
static void xset(Block *b,unsigned r,int64_t v) {
    xdef(b,r);
    for (unsigned i=0;i<GENERAL;i++) if (b->map.x[i]==(int)r) { b->map.konst|=1u<<i; b->map.value[i]=v; }
}
static unsigned fuse(Block *b,unsigned r) { return vectors[vslot(b,(int)r,1)]; }
static unsigned fdef(Block *b,unsigned r) { unsigned s=vslot(b,(int)r,0); b->map.vdirty|=1u<<s; b->vwritten|=UINT64_C(1)<<r; b->single&=~(1u<<r); return vectors[s]; }
static unsigned vuse(Block *b,unsigned r) { return vectors[vslot(b,VR+(int)r,1)]; }
static unsigned vdef(Block *b,unsigned r) { unsigned s=vslot(b,VR+(int)r,0); b->map.vdirty|=1u<<s; b->vwritten|=UINT64_C(1)<<(VR+r); return vectors[s]; }
static void use_cr(Block *b,int write) {
    if (!b->map.cr) { ldw(b->e,27,FIELD(cr)); b->map.cr=1; }
    b->crused=1;
    if (write) b->map.crdirty=b->crwritten=1;
}
// Scalar code follows FPSCR rounding, vector code rounds to nearest and obeys VSCR[NJ].
static void float_mode(Block *b,int vector) {
    if (b->mode==vector) return;
    b->mode=vector;
    ldx(b->e,0,vector?FIELD(host_vector_mode):FIELD(host_scalar_mode));
    w(b->e,0xd51b4400u);                        // msr fpcr,x0
}
static Stub *stub(Block *b,const PpuJitOp *op,int kind) {
    Stub *s=b->stub+b->stubs++;
    *s=(Stub){.map=b->map,.op=op,.pc=b->pc+4*b->index,.refund=(uint8_t)(b->count-b->index),.kind=(uint8_t)kind,.mode=(uint8_t)b->mode};
    return s;
}
static void leaves(Stub *s,uint32_t *at) { s->from[s->sites++]=at; }
// Destinations allocated for a slow path keep their old memory value until the handler runs.
static void clean_x(Stub *s,const Block *b,unsigned r,const Map *before) {
    for (unsigned i=0;i<GENERAL;i++) if (b->map.x[i]==(int)r) {
        if (before->x[i]!=(int)r || !(before->xdirty>>i&1)) s->map.xdirty&=~(1u<<i);
        else if (before->konst>>i&1) { s->map.konst|=1u<<i; s->map.value[i]=before->value[i]; } // never reached the register
    }
}
static void clean_v(Stub *s,const Block *b,int r,uint32_t before) { for (unsigned i=0;i<VECTORS;i++) if (b->map.v[i]==r && !(before>>i&1)) s->map.vdirty&=~(1u<<i); }
static void invoke(Emit *e,const PpuJitOp *op) {
    uintptr_t fn;
    memcpy(&fn,&op->fn,sizeof fn);
    w(e,0xaa1303e0u);                           // mov x0,x19
    imm(e,1,op->word);
    imm(e,16,fn);
    w(e,0xd63f0200u);                           // blr x16
}
#define RT ((op>>21)&31)
#define RA ((op>>16)&31)
#define RB ((op>>11)&31)
#define RC ((op>>6)&31)

// CR field from the host flags of an integer comparison.
static void write_field(Block *b,unsigned field,int sign) {
    Emit *e=b->e;
    w(e,0x52800083u); w(e,0x52800104u);         // w3=4 w4=8
    w(e,0x1a800000u|3<<16|(sign?C_LT:C_LO)<<12|4<<5|3);
    w(e,0x52800044u); w(e,0x1a800000u|3<<16|C_EQ<<12|4<<5|3);
    ldb(e,5,FIELD(so)); w(e,0x2a050063u);
    unsigned lsb=28-4*field;
    w(e,0x33000000u|((32-lsb)&31)<<16|3<<10|3<<5|27); // bfi w27,w3,#lsb,#4
}
static void compare(Block *b,unsigned field,int sign) {
    b->flags=(int)field; b->flags_signed=sign;
    use_cr(b,1);
    if (b->region && b->defer==(int)field) { b->lazy=(int)field+1; return; }
    if (b->live>>field&1) write_field(b,field,sign);
}
static void record(Block *b,uint32_t op,unsigned x) { if (op&1) { w(b->e,0xf100001fu|x<<5); compare(b,0,1); } }
static void set_ca(Emit *e) { w(e,0x9a9f37e3u); stb(e,3,FIELD(ca)); } // cset x3,cs

static uint64_t mask(unsigned mb,unsigned me) {
    uint64_t a=UINT64_MAX>>mb,z=UINT64_MAX<<(63-me);
    return mb<=me?a&z:a|z;
}
// N, immr and imms of a 64 bit logical immediate, or 0.
static uint32_t logical(uint64_t v) {
    if (!v || v==UINT64_MAX) return 0;
    for (unsigned size=64;size>=2;size/=2) {
        uint64_t m=size==64?UINT64_MAX:(UINT64_C(1)<<size)-1,x=v&m;
        for (unsigned i=size;i<64;i+=size) if (((v>>i)&m)!=x) { x=0; break; }
        if (!x || x==m) continue;
        unsigned ones=(unsigned)__builtin_popcountll(x);
        uint64_t run=ones==64?UINT64_MAX:(UINT64_C(1)<<ones)-1;
        for (unsigned r=0;r<size;r++) {
            uint64_t t=r?((run>>r)|(run<<(size-r)))&m:run;
            if (t==x) return (size==64?1u<<22:0)|r<<16|((ones-1)|(size==64?0:(~(2*size-1)&63)))<<10|1u<<31;
        }
    }
    return 0;
}
static void and_imm(Emit *e,unsigned d,unsigned n,uint64_t v) {
    if (v==UINT64_MAX) { if (d!=n) rrr(e,A_ORR,d,31,n); return; }
    uint32_t k=logical(v);
    if (k) w(e,0x92000000u|(k&0x7fffffff)|n<<5|d);
    else { imm(e,2,v); rrr(e,A_AND,d,n,2); }
}
static void add_imm(Emit *e,unsigned d,unsigned n,int64_t v) {
    if (v>=0 && v<4096) w(e,0x91000000u|(uint32_t)v<<10|n<<5|d);
    else if (v<0 && v>-4096) w(e,0xd1000000u|(uint32_t)-v<<10|n<<5|d);
    else if (v>0 && !(v&4095) && v<0x1000000) w(e,0x91400000u|(uint32_t)(v>>12)<<10|n<<5|d);
    else { imm(e,2,(uint64_t)v); rrr(e,A_ADD,d,n,2); }
}
static void rotate(Emit *e,unsigned d,unsigned n,unsigned left) { // 64 bit
    if (left&63) w(e,0x93c00000u|n<<16|(64-(left&63))<<10|n<<5|d); else if (d!=n) rrr(e,A_ORR,d,31,n);
}
static int rotate_word(Block *b,uint32_t op,int insert,int variable) {
    Emit *e=b->e;
    unsigned s=xuse(b,RT),n=variable?xuse(b,RB):0,old=insert?xuse(b,RA):0,sh=RB,mb=RC,me=(op>>1)&31,d;
    uint64_t m=mask(32+mb,32+me);
    if (!insert && !variable && mb<=me) { // common field forms, zero extended
        if (!sh && !mb) { d=xdef(b,RA); and_imm(e,d,s,m); record(b,op,d); return 1; }
        if (me==31-sh && !mb) { d=xdef(b,RA); w(e,0x53000000u|((32-sh)&31)<<16|(31-sh)<<10|s<<5|d); record(b,op,d); return 1; } // lsl
        if (me==31 && sh && mb>=32-sh) { d=xdef(b,RA); w(e,0x53000000u|(32-sh)<<16|(32-sh+31-mb)<<10|s<<5|d); record(b,op,d); return 1; } // ubfx
    }
    if (variable) { w(e,0x4b0003e2u|n<<16); w(e,0x1ac22c01u|s<<5); }       // neg w2,n; ror w1,s,w2
    else if (sh) w(e,0x13800001u|s<<16|(32-sh)<<10|s<<5);                          // ror w1,s,#32-sh
    else w(e,0x2a0003e1u|s<<16);
    if (m>UINT32_MAX) w(e,0xaa018021u);         // orr x1,x1,x1,lsl #32 (wrapping masks see the duplicate)
    if (insert) {
        d=xdef(b,RA);
        imm(e,2,m); rrr(e,A_AND,1,1,2); rrr(e,A_BIC,3,old,2); rrr(e,A_ORR,d,1,3);
    } else { and_imm(e,1,1,m); d=xdef(b,RA); rrr(e,A_ORR,d,31,1); }
    record(b,op,d);
    return 1;
}
static int rotate_double(Block *b,uint32_t op) {
    Emit *e=b->e;
    unsigned xo=(op>>2)&7,sh=RB|((op&2)<<4),k=RC|(op&32),s=xuse(b,RT),d;
    if (xo==4) { // rldcl, rldcr
        unsigned n=xuse(b,RB);
        w(e,0xcb0003e2u|n<<16); w(e,0x9ac22c01u|s<<5); // neg x2,n; ror x1,s,x2
        and_imm(e,1,1,op&2?mask(0,k):mask(k,63));
        d=xdef(b,RA); rrr(e,A_ORR,d,31,1); record(b,op,d); return 1;
    }
    uint64_t m=xo==0?mask(k,63):xo==1?mask(0,k):mask(k,63-sh);
    if (xo==3) {
        unsigned old=xuse(b,RA);
        rotate(e,1,s,sh); d=xdef(b,RA);
        imm(e,2,m); rrr(e,A_AND,1,1,2); rrr(e,A_BIC,3,old,2); rrr(e,A_ORR,d,1,3);
    } else if (xo==0 && sh && k>=64-sh) { d=xdef(b,RA); w(e,0xd3400000u|(64-sh)<<16|(64-sh+63-k)<<10|s<<5|d); } // ubfx
    else if (xo==1 && sh && k==63-sh) { d=xdef(b,RA); w(e,0xd3400000u|(64-sh)<<16|(63-sh)<<10|s<<5|d); } // lsl
    else { unsigned from=s; if (sh) { rotate(e,1,s,sh); from=1; } d=xdef(b,RA); and_imm(e,d,from,m); }
    record(b,op,d);
    return 1;
}
static int logic(Block *b,uint32_t op,uint32_t v,int invert) {
    int64_t k;
    if (v==A_ORR && RT==RB && !invert && !(op&1) && known(b,RT,&k)) { xset(b,RA,k); return 1; }
    unsigned s=xuse(b,RT),n=xuse(b,RB),d=xdef(b,RA);
    if (v==A_ORR && s==n && !invert) { if (d!=s) rrr(b->e,A_ORR,d,31,s); }
    else rrr(b->e,v,d,s,n);
    if (invert) rrr(b->e,A_ORN,d,31,d);
    record(b,op,d);
    return 1;
}
static int three(Block *b,uint32_t op,uint32_t v,int swap) {
    unsigned a=xuse(b,RA),n=xuse(b,RB),d=xdef(b,RT);
    rrr(b->e,v,d,swap?n:a,swap?a:n);
    record(b,op,d);
    return 1;
}
static int carry(Block *b,uint32_t op,int invert,int kind) { // kind 0 rb, 1 zero, 2 minus one, with CA in for 1..3
    Emit *e=b->e;
    unsigned a=xuse(b,RA),n=kind==0 || kind==3?xuse(b,RB):31,d;
    if (kind) { ldb(e,3,FIELD(ca)); w(e,0xf100047fu); } // subs xzr,x3,#1 sets C from CA
    if (kind==2) { imm(e,2,UINT64_MAX); n=2; }
    if (invert) { rrr(e,A_ORN,1,31,a); a=1; }
    if (!kind && invert) { d=xdef(b,RT); w(e,0xeb1f03ffu); }  // cmp xzr,xzr sets C
    else d=xdef(b,RT);
    if (!kind && !invert) rrr(e,0xab000000u,d,a,n); else rrr(e,0xba000000u,d,a,n); // adds or adcs
    set_ca(e);
    record(b,op,d);
    return 1;
}
static int shift(Block *b,uint32_t op,uint32_t v,int word,int left) {
    Emit *e=b->e;
    unsigned s=xuse(b,RT),n=xuse(b,RB),d;
    if (word) { // six bit counts: a 64 bit shift of the zero extended word
        w(e,0x2a0003e1u|s<<16); rrr(e,v,1,1,n);
        d=xdef(b,RA);
        if (left) w(e,0x2a0103e0u|d); else rrr(e,A_ORR,d,31,1);
    } else {
        rrr(e,v,1,s,n);
        w(e,0xf27a001fu|n<<5);                  // tst n,#64
        d=xdef(b,RA);
        w(e,0x9a800000u|1<<16|C_NE<<12|31<<5|d); // csel d,xzr,x1,ne
    }
    record(b,op,d);
    return 1;
}
static int shift_right_signed(Block *b,uint32_t op,int word,unsigned n) {
    Emit *e=b->e;
    unsigned s=xuse(b,RT),d;
    if (word) w(e,0x93407c01u|s<<5); else rrr(e,A_ORR,1,31,s); // sxtw x1,s
    d=xdef(b,RA);
    if (n) { // CA: negative and any one bit lost
        and_imm(e,2,1,(UINT64_C(1)<<n)-1);
        rrr(e,0x8a80fc00u,2,2,1);               // and x2,x2,x1,asr #63
        w(e,0xf100005fu); w(e,0x1a9f07e3u);     // cmp x2,#0; cset w3,ne
        stb(e,3,FIELD(ca));
        w(e,0x9340fc00u|n<<16|1<<5|d);          // asr d,x1,#n
    } else { stb(e,31,FIELD(ca)); rrr(e,A_ORR,d,31,1); }
    record(b,op,d);
    return 1;
}
static int crop(Block *b,uint32_t op) {
    Emit *e=b->e;
    unsigned xo=(op>>1)&1023,bt=RT,ba=RA,bb=RB;
    use_cr(b,1);
    b->flags=-1;
    if (ba==bb && bt==ba && (xo==193 || xo==289)) { // clear or set one bit
        imm(e,2,0x80000000u>>bt); w(e,(xo==193?0x0a22037bu:0x2a02037bu)); return 1;
    }
    w(e,0x53007f61u|(31-ba)<<16); w(e,0x53007f62u|(31-bb)<<16); // lsr w1,w27 / w2
    static const struct { uint16_t xo; uint32_t v; } ops[]={{257,0x0a020021},{129,0x0a220021},{449,0x2a020021},{417,0x2a220021},{193,0x4a020021},{33,0x2a020021},{225,0x0a020021},{289,0x4a020021}};
    for (unsigned i=0;i<8;i++) if (ops[i].xo==xo) w(e,ops[i].v);
    if (xo==33 || xo==225 || xo==289) w(e,0x2a2103e1u); // mvn w1,w1
    w(e,0x33000000u|((bt+1)&31)<<16|0<<10|1<<5|27);     // bfi w27,w1,#31-bt,#1
    return 1;
}
static int integer(Block *b,uint32_t op,const PpuJitOp *ins) {
    Emit *e=b->e;
    unsigned m=op>>26,d;
    int64_t si=(int16_t)op;
    uint64_t ui=op&65535;
    switch (m) {
    case 14: case 15: {
        int64_t k=m==15?si*65536:si;
        int64_t v=0;
        if (!RA || known(b,RA,&v)) { xset(b,RT,(int64_t)((uint64_t)v+(uint64_t)k)); return 1; }
        int root=b->sum[RA].base; int64_t from=root?b->sum[RA].at:0;
        if (!root) root=(int)RA+1;
        unsigned a=xuse(b,RA); d=xdef(b,RT); add_imm(e,d,a,k);
        if (root!=(int)RT+1 && from+k>-32768 && from+k<32768) { b->sum[RT].base=(int8_t)root; b->sum[RT].at=(int32_t)(from+k); }
        return 1;
    }
    case 7: { unsigned a=xuse(b,RA); imm(e,2,(uint64_t)si); d=xdef(b,RT); rrr(e,A_MUL,d,a,2); return 1; }
    case 8: { unsigned a=xuse(b,RA); imm(e,2,(uint64_t)si); d=xdef(b,RT); rrr(e,0xeb000000u,d,2,a); set_ca(e); return 1; }
    case 12: case 13: { unsigned a=xuse(b,RA); imm(e,2,(uint64_t)si); d=xdef(b,RT); rrr(e,0xab000000u,d,a,2); set_ca(e); record(b,m&1,d); return 1; }
    case 24: case 25: case 26: case 27: {
        uint64_t k=m&1?ui<<16:ui;
        int64_t v;
        if (known(b,RT,&v)) { xset(b,RA,m<26?v|(int64_t)k:v^(int64_t)k); return 1; }
        unsigned s=xuse(b,RT);
        d=xdef(b,RA);
        if (!k) { if (d!=s) rrr(e,A_ORR,d,31,s); return 1; }
        uint32_t l=logical(k);
        if (l) w(e,(m<26?0xb2000000u:0xd2000000u)|(l&0x7fffffff)|s<<5|d);
        else { imm(e,2,k); rrr(e,m<26?A_ORR:A_EOR,d,s,2); }
        return 1;
    }
    case 28: case 29: { unsigned s=xuse(b,RT); d=xdef(b,RA); and_imm(e,d,s,m&1?ui<<16:ui); if (!ui) imm(e,d,0); record(b,1,d); return 1; }
    case 10: case 11: {
        unsigned a=xuse(b,RA); int64_t k=m==10?(int64_t)ui:si;
        uint32_t wide=RT&1?0x80000000u:0;
        if (k>=0 && k<4096) w(e,0x7100001fu|wide|(uint32_t)k<<10|a<<5);
        else if (k<0 && k>-4096) w(e,0x3100001fu|wide|(uint32_t)-k<<10|a<<5);
        else { imm(e,2,(uint64_t)k); w(e,0x6b00001fu|wide|2<<16|a<<5); }
        compare(b,RT>>2,m==11); return 1;
    }
    case 20: return rotate_word(b,op,1,0);
    case 21: return rotate_word(b,op,0,0);
    case 23: return rotate_word(b,op,0,1);
    case 30: return rotate_double(b,op);
    case 19:
        switch ((op>>1)&1023) {
        case 150: w(e,0xd5033bbfu); return 1; // isync: dmb ish orders it against the other threads
        case 0: use_cr(b,1); b->flags=-1; w(e,0x53000000u|(28-4*(RA>>2))<<16|(31-4*(RA>>2))<<10|27<<5|1);
            w(e,0x33000000u|((4+4*(RT>>2))&31)<<16|3<<10|1<<5|27); return 1;
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: return crop(b,op);
        default: return 0;
        }
    case 31: break;
    default: return 0;
    }
    unsigned xo=(op>>1)&1023;
    switch (xo) {
    case 0: case 32: { unsigned a=xuse(b,RA),n=xuse(b,RB); w(e,0x6b00001fu|(RT&1?0x80000000u:0)|n<<16|a<<5); compare(b,RT>>2,!xo); return 1; }
    case 266: return three(b,op,A_ADD,0);
    case 40: return three(b,op,A_SUB,1);
    case 233: return three(b,op,A_MUL,0);
    case 235: return three(b,op,0x9b207c00u,0);  // smull
    case 73: return three(b,op,0x9b407c00u,0);   // smulh
    case 9: return three(b,op,0x9bc07c00u,0);    // umulh
    case 75: case 11: { unsigned a=xuse(b,RA),n=xuse(b,RB); d=xdef(b,RT); rrr(e,xo==75?0x9b207c00u:0x9ba07c00u,d,a,n); w(e,(xo==75?0x9360fc00u:0xd360fc00u)|d<<5|d); record(b,op,d); return 1; }
    case 104: { unsigned a=xuse(b,RA); d=xdef(b,RT); rrr(e,A_SUB,d,31,a); record(b,op,d); return 1; }
    case 459: case 457: { unsigned a=xuse(b,RA),n=xuse(b,RB); d=xdef(b,RT); rrr(e,xo==459?0x1ac00800u:0x9ac00800u,d,a,n); record(b,op,d); return 1; }
    case 491: case 489: { // INT_MIN / -1 goes to the handler
        unsigned a=xuse(b,RA),n=xuse(b,RB); Map before=b->map;
        d=xdef(b,RT);
        if (op&1) { use_cr(b,1); b->defer=-1; }
        Stub *s=stub(b,ins,STUB_SLOW); clean_x(s,b,RT,&before);
        w(e,(xo==491?0x3100041fu:0xb100041fu)|n<<5); leaves(s,bcond(e,C_EQ)); // cmn n,#1
        rrr(e,xo==491?0x1ac00c00u:0x9ac00c00u,d,a,n);
        record(b,op,d); b->flags=-1; s->back=e->p; return 1;
    }
    case 8: return carry(b,op,1,0);
    case 10: return carry(b,op,0,0);
    case 136: return carry(b,op,1,3);
    case 138: return carry(b,op,0,3);
    case 200: return carry(b,op,1,1);
    case 202: return carry(b,op,0,1);
    case 232: return carry(b,op,1,2);
    case 234: return carry(b,op,0,2);
    case 28: return logic(b,op,A_AND,0);
    case 60: return logic(b,op,A_BIC,0);
    case 444: return logic(b,op,A_ORR,0);
    case 412: return logic(b,op,A_ORN,0);
    case 316: return logic(b,op,A_EOR,0);
    case 284: return logic(b,op,A_EON,0);
    case 124: return logic(b,op,A_ORR,1);
    case 476: return logic(b,op,A_AND,1);
    case 954: case 922: case 986: { unsigned s=xuse(b,RT); d=xdef(b,RA); w(e,(xo==954?0x93401c00u:xo==922?0x93403c00u:0x93407c00u)|s<<5|d); record(b,op,d); return 1; }
    case 26: case 58: { unsigned s=xuse(b,RT); d=xdef(b,RA); w(e,(xo==26?0x5ac01000u:0xdac01000u)|s<<5|d); record(b,op,d); return 1; }
    case 24: return shift(b,op,0x9ac02000u,1,1);
    case 536: return shift(b,op,0x9ac02400u,1,0);
    case 27: return shift(b,op,0x9ac02000u,0,1);
    case 539: return shift(b,op,0x9ac02400u,0,0);
    case 824: return shift_right_signed(b,op,1,RB);
    case 826: case 827: return shift_right_signed(b,op,0,RB|((op&2)<<4));
    case 19: use_cr(b,0); d=xdef(b,RT); w(e,0x2a1b03e0u|d); return 1;
    case 144: {
        uint32_t k=0;
        for (unsigned i=0;i<8;i++) if (op&(0x1000u<<i)) k|=15u<<(4*i);
        unsigned s=xuse(b,RT);
        use_cr(b,1); b->flags=-1;
        if (k==UINT32_MAX) { w(e,0x2a0003fbu|s<<16); return 1; }
        imm(e,2,k); w(e,0x0a020001u|s<<5); w(e,0x0a22037bu); w(e,0x2a01037bu); return 1;
    }
    case 339: case 467: {
        unsigned spr=RA|RB<<5,at=spr==8?R_LR:spr==9?R_CTR:0;
        if (spr==256) { if (xo==339) { d=xdef(b,RT); ldw(e,d,FIELD(vrsave)); } else stw(e,xuse(b,RT),FIELD(vrsave)); return 1; }
        if (!at) return 0;
        if (xo==339) { unsigned v=xuse(b,at); d=xdef(b,RT); rrr(e,A_ORR,d,31,v); } else { unsigned v=xuse(b,RT); d=xdef(b,at); rrr(e,A_ORR,d,31,v); }
        return 1;
    }
    case 598: case 854: w(e,0xd5033bbfu); return 1; // sync, lwsync, eieio
    case 54: case 86: case 246: case 278: case 342: case 374: case 822: case 982: return 1; // hints
    case 6: case 38: { // lvsl, lvsr
        unsigned n=xuse(b,RB);
        if (RA) rrr(e,A_ADD,1,xuse(b,RA),n); else rrr(e,A_ORR,1,31,n);
        w(e,0x12000c21u);                       // and w1,w1,#15
        if (xo==38) { w(e,0x52800202u); w(e,0x4b010041u); } // 16-n
        imm(e,17,UINT64_C(0x0405060700010203)); w(e,0x9e670220u|1); imm(e,17,UINT64_C(0x0c0d0e0f08090a0b)); w(e,0x4e181e20u|1);
        vdup(e,0,0,1);
        d=vdef(b,RT); rrr(e,V3(V_ADD,0),d,0,1); return 1;
    }
    default: return 0;
    }
}
// Guest address in x1. Jumps to the slow path when the page is absent, the span
// crosses a page or the store hits decoded code.
static void locate(Block *b,Stub *s,unsigned bytes,int store) {
    Emit *e=b->e;
    w(e,0x53107c23u);                           // lsr w3,w1,#16
    w(e,0xf8637a84u);                           // ldr x4,[x20,x3,lsl #3]
    leaves(s,e->p); w(e,0xb4000004u);           // cbz x4
    if (store) {                                // inside 4 KiB one mark covers the span
        if (bytes>1 && bytes<16) { w(e,0x12002c26u); w(e,0x710000dfu|(4096-bytes)<<10); leaves(s,bcond(e,C_HI)); } // and w6,w1,#0xfff
        w(e,0x530c7c27u); w(e,0x38676b07u); leaves(s,cbnz(e,7)); // ldrb w7,[x24,w1 lsr 12]
        w(e,0x12003c25u);                       // and w5,w1,#0xffff
        return;
    }
    w(e,0x12003c25u);
    if (bytes>1 && bytes<16) { w(e,0x52800006u|(65536-bytes)<<5); w(e,0x6b0600bfu); leaves(s,bcond(e,C_HI)); }
}
// Whether op leaves GPR r alone. Unknown forms count as writes.
static int keeps(uint32_t op,unsigned r) {
    unsigned m=op>>26;
    if (m==10 || m==11 || m==4 || m==59 || m==63 || (m>=48 && m<=55 && !(m&1)) || (m>=36 && m<=44 && !(m&1) && (m&4))) return 1;
    if (m==46) return r<RT;
    if (m==47) return 1;
    if (m>=32 && m<=55) return RT!=r && (!(m&1) || RA!=r);
    if (m==58) return RT!=r && ((op&3)!=1 || RA!=r);
    if (m==62) return !(op&3) || RA!=r;
    if (m==31) { unsigned xo=(op>>1)&1023; if (xo==103 || xo==359 || xo==231 || xo==487) return 1; }
    if (m==7 || m==8 || (m>=12 && m<=15)) return RT!=r;
    if (m>=20 && m<=30) return RA!=r;
    if (m==31) return RT!=r && RA!=r;
    return 0;
}
static int displacement(uint32_t op,int32_t *at,unsigned *bytes,int *store) { // D and DS form accesses without update
    static const uint8_t size[]={4,1,4,1,2,2,2};
    unsigned m=op>>26;
    *at=(int16_t)op;
    if (m>=32 && m<=44 && !(m&1)) { *bytes=size[(m-32)/2]; *store=(m&4)!=0; return 1; }
    if (m>=48 && m<=54 && !(m&1)) { *bytes=m&2?8:4; *store=m>=52; return 1; }
    if ((m==58 || m==62) && !(op&1) && !(m==62 && op&2)) { *bytes=op&2?4:8; *store=m==62; *at&=~3; return 1; }
    return 0;
}
// An access as base register plus constant. Quadword forms ignore the low address bits, so
// they reach up to 15 bytes below. "steady" says which GPRs still hold what they hold now.
typedef struct { unsigned base; int32_t at,low,high; int store; } Reach;
static int reach(const Block *b,uint32_t op,uint32_t steady,Reach *t) {
    unsigned bytes,xo=(op>>1)&1023; int64_t c;
    if (displacement(op,&t->at,&bytes,&t->store)) { t->base=RA; t->low=t->at; }
    else if (op>>26==31 && (xo==103 || xo==359 || xo==231 || xo==487)) {
        t->store=xo==231 || xo==487; bytes=16; t->at=0;
        if (!RA) t->base=RB;
        else if (steady>>RA&1 && known(b,RA,&c)) t->base=RB;
        else if (steady>>RB&1 && known(b,RB,&c)) t->base=RA;
        else return 0;
        if (RA) { if (c<-32768 || c>32767) return 0; t->at=(int32_t)c; }
        t->low=t->at-15;
    } else return 0;
    if (!(steady>>t->base&1) || (!t->base && op>>26!=31)) return 0;
    int32_t shift=0;
    if (b->sum[t->base].base) { shift=b->sum[t->base].at; t->base=(unsigned)b->sum[t->base].base-1; if (!(steady>>t->base&1)) return 0; }
    t->high=t->at+(int32_t)bytes+shift; t->at+=shift; t->low+=shift;
    return 1;
}
// Several accesses off one base register are checked together. The slot holds the
// host address of base+low, or zero when some part needs the slow path.
static int windowed(Block *b,uint32_t op,unsigned *offset) {
    Emit *e=b->e;
    Reach own;
    if (!reach(b,op,~0u,&own)) return -1;
    unsigned base=own.base,uses=1; int stores=own.store;
    int32_t low=own.low,high=own.high;
    for (unsigned i=0;i<GENERAL;i++) if (b->map.x[i]==(int)(R_WINDOW+base)) {
        if (low>=b->window[base].low && high<=b->window[base].high && (!own.store || b->window[base].store)) {
            b->used_x[i]=++b->clock; b->pin_x|=1u<<i; *offset=(unsigned)(own.at-b->window[base].low); return general[i];
        }
        break;
    }
    int64_t constant;
    if (known(b,base,&constant)) return -1;
    if (op>>26<48 && op>>26!=31 && (op>>26==58 || !own.store) && RT==base) return -1; // the load replaces its own base
    uint32_t steady=0;
    for (unsigned r=0;r<32;r++) if (r==base || b->sum[r].base==(int)base+1 || known(b,r,&constant)) steady|=1u<<r;
    for (unsigned i=b->index;i<b->body;i++) {
        uint32_t next=b->ops[i].word;
        Reach t;
        if (i>b->index && reach(b,next,steady,&t) && t.base==base) {
            int32_t l=t.low<low?t.low:low,h=t.high>high?t.high:high;
            if (h-l<=4096) { low=l; high=h; stores|=t.store; ++uses; }
        }
        for (uint32_t left=steady;left;left&=left-1) { unsigned r=(unsigned)__builtin_ctz(left); if (!keeps(next,r)) steady&=~(1u<<r); }
        if (!(steady>>base&1)) break;
    }
    if (uses<2) return -1;
    unsigned r=xuse(b,base),h=general[xslot(b,R_WINDOW+base,0)],span=(unsigned)(high-low);
    b->window[base].low=low; b->window[base].high=high; b->window[base].store=(uint8_t)stores;
    *offset=(unsigned)(own.at-low);
    add_imm(e,1,r,low);
    w(e,0x53107c23u); w(e,0xf8637a84u);         // lsr w3,w1,#16; ldr x4,[x20,x3,lsl #3]
    w(e,0x12003c25u); rrr(e,A_ADD,h,4,5);
    if (span-1<4096) w(e,0x110000a6u|(span-1)<<10); // add w6,w5,#span-1
    w(e,0x53107cc6u);                           // lsr w6,w6,#16: beyond the 64 KiB page
    if (stores) {
        w(e,0x530c7c27u); w(e,0x38676b07u);     // code marks of both ends
        w(e,0x11000028u|(span-1)<<10); w(e,0x530c7d08u); w(e,0x38686b08u);
        w(e,0x2a0700c6u); w(e,0x2a0800c6u);
    }
    w(e,0xf100009fu); w(e,0x7a4018c0u);         // cmp x4,#0; ccmp w6,#0,#0,ne
    w(e,0x9a800000u|31u<<16|C_EQ<<12|h<<5|h);   // csel h,h,xzr,eq
    b->flags=-1;
    return (int)h;
}
static void effective(Block *b,uint32_t op,int indexed,int64_t disp) {
    Emit *e=b->e;
    if (indexed) {
        unsigned n=xuse(b,RB);
        if (RA) rrr(e,A_ADD,1,xuse(b,RA),n); else rrr(e,A_ORR,1,31,n);
        return;
    }
    int64_t base=0;
    if (!RA || known(b,RA,&base)) imm(e,1,(uint32_t)(base+disp));
    else add_imm(e,1,xuse(b,RA),disp);
}
static int transfer(Block *b,uint32_t op,const PpuJitOp *ins) {
    Emit *e=b->e;
    unsigned m=op>>26,bytes,store,update=0,sign=0,fp=0,swap=0;
    int64_t disp=(int16_t)op;
    int indexed=m==31;
    if (m>=32 && m<=45) {
        static const uint8_t size[]={4,1,4,1,2,2,2};
        bytes=size[(m-32)/2]; store=(m&4)!=0; update=m&1; sign=(m&~1u)==42;
    } else if (m>=48 && m<=55) { bytes=m&2?8:4; store=m>=52; update=m&1; fp=1; }
    else if (m==58 || m==62) { if ((op&3)==3) return 0; bytes=(op&3)==2?4:8; store=m==62; update=(op&3)==1; sign=(op&3)==2; disp&=~INT64_C(3); }
    else if (indexed) {
        static const struct { uint16_t xo; uint8_t bytes,store,update,sign,fp,swap; } forms[]={
            {23,4,0,0,0,0,0},{55,4,0,1,0,0,0},{21,8,0,0,0,0,0},{53,8,0,1,0,0,0},{87,1,0,0,0,0,0},{119,1,0,1,0,0,0},{279,2,0,0,0,0,0},{311,2,0,1,0,0,0},
            {343,2,0,0,1,0,0},{375,2,0,1,1,0,0},{341,4,0,0,1,0,0},{373,4,0,1,1,0,0},{151,4,1,0,0,0,0},{183,4,1,1,0,0,0},{149,8,1,0,0,0,0},{181,8,1,1,0,0,0},
            {215,1,1,0,0,0,0},{247,1,1,1,0,0,0},{407,2,1,0,0,0,0},{439,2,1,1,0,0,0},{535,4,0,0,0,1,0},{567,4,0,1,0,1,0},{599,8,0,0,0,1,0},{631,8,0,1,0,1,0},
            {663,4,1,0,0,1,0},{695,4,1,1,0,1,0},{727,8,1,0,0,1,0},{759,8,1,1,0,1,0},{534,4,0,0,0,0,1},{790,2,0,0,0,0,1},{532,8,0,0,0,0,1},
            {662,4,1,0,0,0,1},{918,2,1,0,0,0,1},{660,8,1,0,0,0,1}};
        unsigned k=0,xo=(op>>1)&1023;
        while (k<sizeof forms/sizeof *forms && forms[k].xo!=xo) ++k;
        if (k==sizeof forms/sizeof *forms) return 0;
        bytes=forms[k].bytes; store=forms[k].store; update=forms[k].update; sign=forms[k].sign; fp=forms[k].fp; swap=forms[k].swap;
    } else return 0;
    if (update && (!RA || (!store && !fp && RA==RT))) return 0;
    if (fp) float_mode(b,0);
    unsigned off=0;
    int near=indexed || update?-1:windowed(b,op,&off);
    if (near<0) effective(b,op,indexed,disp);
    unsigned size=bytes==8?3:bytes==4?2:bytes==2?1:0,value=0;
    Map before=b->map; uint32_t vdirty=b->map.vdirty;
    if (store) value=fp?fuse(b,RT):xuse(b,RT);
    if (update) xdef(b,RA);
    if (!store) value=fp?fdef(b,RT):xdef(b,RT);
    Stub *s=stub(b,ins,STUB_SLOW);
    if (update) clean_x(s,b,RA,&before);
    if (!store) { if (fp) clean_v(s,b,(int)RT,vdirty); else clean_x(s,b,RT,&before); }
    if (near>=0) { leaves(s,e->p); w(e,0xb4000000u|(unsigned)near); } // cbz
    int direct=near>=0 && off%bytes==0 && off/bytes<4096;
    if (near>=0 && !direct) imm(e,5,off);
    static const uint32_t reverse[]={0,0x5ac00400,0x5ac00800,0xdac00c00};
    if (store) {
        if (fp && bytes==4) { // narrow without rounding, denormal results through the handler
            w(e,0x9e660008u|value<<5);          // fmov x8,d
            w(e,0xd374f902u); w(e,0xf10e005fu); // ubfx x2,x8,#52,#11; cmp x2,#896
            uint32_t *normal=bcond(e,C_HI);
            w(e,0xd37ff903u); leaves(s,e->p); w(e,0xb5000003u); // lsl x3,x8,#1; cbnz x3
            aim(normal,e->p);
            w(e,0xd360fd03u); w(e,0x12020463u); // lsr x3,x8,#32; and w3,w3,#0xc0000000
            w(e,0xd35de908u); w(e,0x2a030108u); // ubfx x8,x8,#29,#30; orr w8,w8,w3
        } else if (fp) w(e,0x9e660008u|value<<5);
        if (near<0) locate(b,s,bytes,1);
        unsigned from=fp?8:value;
        if (!swap && bytes>1) { w(e,reverse[size]|from<<5|8); from=8; }
        if (direct) w(e,0x39000000u|size<<30|(off/bytes)<<10|(unsigned)near<<5|from);
        else w(e,0x38256800u|size<<30|(near<0?4u:(unsigned)near)<<5|from); // str x8,[x4,x5]
    } else {
        if (near<0) locate(b,s,bytes,0);
        if (direct) w(e,0x39400008u|size<<30|(off/bytes)<<10|(unsigned)near<<5);
        else w(e,0x38656808u|size<<30|(near<0?4u:(unsigned)near)<<5); // ldr x8,[x4,x5]
        if (!swap && bytes>1) w(e,reverse[size]|8<<5|8);
        if (fp && bytes==4) { // signaling NaN payloads through the handler
            w(e,0x1e270100u); w(e,0x1e202000u); leaves(s,bcond(e,C_VS)); // fmov s0,w8; fcmp s0,s0
            w(e,0x1e22c000u|value); b->single|=1u<<RT; // fcvt d,s0
        } else if (fp) w(e,0x9e670100u|value);  // fmov d,x8
        else if (sign) w(e,(bytes==4?0x93407d00u:0x93403d00u)|value);
        else if (value!=8) w(e,(bytes==8?0xaa0803e0u:bytes==2?0x53003d00u:0x2a0803e0u)|value);
    }
    if (update) rrr(e,A_ORR,xuse(b,RA),31,1);
    s->back=e->p;
    b->flags=-1;
    return 1;
}
static int vector_transfer(Block *b,uint32_t op,const PpuJitOp *ins) {
    Emit *e=b->e;
    unsigned xo=(op>>1)&1023;
    int store=xo==231 || xo==487,left=xo==519 || xo==775,right=xo==551 || xo==807;
    if (!(xo==103 || xo==359 || xo==7 || xo==39 || xo==71 || store || left || right)) return 0;
    unsigned off=0;
    int near=left || right || xo==7 || xo==39 || xo==71?-1:windowed(b,op,&off);
    if (near<0) effective(b,op,1,0);
    uint32_t dirty=b->map.vdirty;
    unsigned v=store?vuse(b,RT):vdef(b,RT);
    Stub *s=stub(b,ins,STUB_SLOW);
    if (!store) clean_v(s,b,VR+(int)RT,dirty);
    if (near>=0) { // host pages are aligned to 16 bytes
        leaves(s,e->p); w(e,0xb4000000u|(unsigned)near);
        add_imm(e,5,(unsigned)near,off); w(e,0x927ceca5u); // and x5,x5,#~15
        if (store) { rev32b(e,0,v); w(e,0x3d8000a0u); }
        else { w(e,0x3dc000a0u|v); rev32b(e,v,v); }
        s->back=e->p; b->flags=-1;
        return 1;
    }
    locate(b,s,16,store);
    w(e,0x121c6ca5u);                         // and w5,w5,#0xfffffff0
    if (store) { rev32b(e,0,v); w(e,0x3ca56880u); } // str q0,[x4,x5]
    else if (left || right) { // bytes i+n, or i+n-16, with everything outside the quadword zero
        w(e,0x3ce56880u);
        w(e,0x12000c21u);
        if (right) w(e,0x51004021u);            // sub w1,w1,#16
        imm(e,17,UINT64_C(0x0706050403020100)); w(e,0x9e670220u|1); imm(e,17,UINT64_C(0x0f0e0d0c0b0a0908)); w(e,0x4e181e20u|1);
        vdup(e,0,2,1); rrr(e,V3(V_ADD,0),1,1,2);
        rrr(e,V_TBL1,v,0,1); rev32b(e,v,v);
    } else { w(e,0x3ce56880u|v); rev32b(e,v,v); }
    s->back=e->p;
    b->flags=-1;
    return 1;
}

// Scalar floating point. A NaN result is recomputed by the handler, which knows
// the operand priority of the architecture.
static void as_single(Block *b,Stub *s,unsigned host,unsigned r) {
    Emit *e=b->e;
    if (b->single>>r&1) return;
    w(e,0x1e624000u|host<<5|1); w(e,0x1e22c021u); // fcvt s1,d; fcvt d1,s1
    w(e,0x1e602000u|host<<16|1<<5); leaves(s,bcond(e,C_NE));
}
static int scalar(Block *b,uint32_t op,const PpuJitOp *ins) {
    Emit *e=b->e;
    int single=op>>26==59;
    unsigned kind=(op>>1)&31,xo=(op>>1)&1023;
    if (op&1) return 0; // CR1 from FPSCR
    float_mode(b,0);
    uint32_t before=b->map.vdirty;
    switch (kind) {
    case 18: case 20: case 21: case 25: case 22: case 28: case 29: case 30: case 31: {
        unsigned a=kind==22?0:fuse(b,RA),n=kind==25?0:fuse(b,RB),c=kind>=25?fuse(b,RC):0;
        uint32_t known=b->single;
        unsigned d=fdef(b,RT);
        b->single=known;
        Stub *s=stub(b,ins,STUB_SLOW); clean_v(s,b,(int)RT,before);
        // Straight into the target when it holds no operand: the slow path reads those from memory
        unsigned to=kind<30 && d!=a && d!=n && d!=c?d:0;
        if (kind==22 || kind==25) to=kind==22?(d!=n?d:0):(d!=a && d!=c?d:0); else if (kind<25) to=d!=a && d!=n?d:0;
        switch (kind) {
        case 18: rrr(e,0x1e601800u,to,a,n); break;
        case 20: rrr(e,0x1e603800u,to,a,n); break;
        case 21: rrr(e,0x1e602800u,to,a,n); break;
        case 25: rrr(e,0x1e600800u,to,a,c); break;
        case 22: rr(e,0x1e61c000u,to,n); break;
        default: { // fmadd, or fnmsub for a*c-b
            int minus=kind==28 || kind==30;
            if (!single) { w(e,(minus?0x1f608000u:0x1f400000u)|c<<16|n<<10|a<<5|to); break; }
            as_single(b,s,a,RA); as_single(b,s,n,RB); as_single(b,s,c,RC);
            w(e,0x1e624000u|a<<5|0); w(e,0x1e624000u|c<<5|1); w(e,0x1e624000u|n<<5|2);
            w(e,(minus?0x1f208000u:0x1f000000u)|1<<16|2<<10|0<<5|0);
            w(e,0x1e22c000u|to);                // fcvt d,s0
        } }
        if (single && kind<28) { w(e,0x1e624000u|to<<5); w(e,0x1e22c000u|to); }
        w(e,0x1e602000u|to<<16|to<<5); leaves(s,bcond(e,C_VS)); // fcmp d0,d0
        if (kind>=30) w(e,0x1e614000u|0<<5|d); else if (!to) w(e,0x1e604000u|d); // fneg or fmov
        s->back=e->p;
        if (single) b->single|=1u<<RT; else b->single&=~(1u<<RT);
        b->flags=-1;
        return 1;
    }
    }
    if (single) return 0;
    if (kind==23) {
        unsigned a=fuse(b,RA),n=fuse(b,RB),c=fuse(b,RC); uint32_t both=(b->single>>RB)&(b->single>>RC)&1;
        unsigned d=fdef(b,RT);
        w(e,0x1e602008u|a<<5);                  // fcmp a,#0
        w(e,0x1e600c00u|n<<16|C_GE<<12|c<<5|d); b->single|=both<<RT; b->flags=-1; return 1;
    }
    switch (xo) {
    case 72: case 40: case 264: case 136: {
        unsigned n=fuse(b,RB); uint32_t keep=b->single>>RB&1;
        unsigned d=fdef(b,RT);
        if (xo==136) { w(e,0x1e60c000u|n<<5|d); w(e,0x1e614000u|d<<5|d); }
        else w(e,(xo==72?0x1e604000u:xo==40?0x1e614000u:0x1e60c000u)|n<<5|d);
        b->single|=keep<<RT; return 1;
    }
    case 12: case 15: case 815: {
        unsigned n=fuse(b,RB),d=fdef(b,RT);
        Stub *s=stub(b,ins,STUB_SLOW); clean_v(s,b,(int)RT,before);
        w(e,0x1e602000u|n<<16|n<<5); leaves(s,bcond(e,C_VS));
        if (xo==12) { w(e,0x1e624000u|n<<5); w(e,0x1e22c000u|d); b->single|=1u<<RT; }
        else if (xo==815) { w(e,0x9e780001u|n<<5); w(e,0x9e670020u|d); }
        else { w(e,0x1e780001u|n<<5); w(e,0xb24d3021u); w(e,0x9e670020u|d); } // orr x1,x1,#0xfff8<<48
        s->back=e->p; b->flags=-1; return 1;
    }
    case 846: { unsigned n=fuse(b,RB),d=fdef(b,RT); w(e,0x5e61d800u|n<<5|d); return 1; } // scvtf d,d
    case 0: case 32: {
        unsigned a=fuse(b,RA),n=fuse(b,RB),lsb=28-4*(RT>>2);
        w(e,0x1e602000u|n<<16|a<<5);
        w(e,0x52800023u); w(e,0x1a800463u|C_NE<<12|3<<16); // w3=1; cinc w3,w3,eq
        w(e,0x52800084u); w(e,0x1a800000u|3<<16|C_GT<<12|4<<5|3);
        w(e,0x52800104u); w(e,0x1a800000u|3<<16|C_MI<<12|4<<5|3);
        use_cr(b,1);
        if (b->live>>(RT>>2)&1) w(e,0x33000000u|((32-lsb)&31)<<16|3<<10|3<<5|27);
        ldw(e,5,FIELD(fpscr)); w(e,0x33140c65u); stw(e,5,FIELD(fpscr)); // bfi w5,w3,#12,#4
        b->flags=(int)(RT>>2); b->flags_signed=2; return 1;
    }
    default: return 0;
    }
}

static int vbin(Block *b,uint32_t op,uint32_t v,int swap) {
    unsigned a=vuse(b,RA),n=vuse(b,RB),d=vdef(b,RT);
    rrr(b->e,v,d,swap?n:a,swap?a:n);
    return 1;
}
static void summary(Block *b,unsigned v) { // CR6: all true, none true
    Emit *e=b->e;
    w(e,0x0f0c8400u|v<<5|1); w(e,0x9e660022u);  // shrn v1.8b,v.8h,#4; fmov x2,d1
    w(e,0xf100005fu); w(e,0x1a9f17e3u);         // cmp x2,#0; cset w3,eq
    w(e,0xb100045fu); w(e,0x1a9f17e4u);         // cmn x2,#1; cset w4,eq
    w(e,0x531f7863u); w(e,0x2a040c63u);         // lsl w3,w3,#1; orr w3,w3,w4,lsl #3
    use_cr(b,1);
    w(e,0x331c0c7bu);                           // bfi w27,w3,#4,#4
    b->flags=-1;
}
static int vcompare(Block *b,uint32_t op,uint32_t v) {
    vbin(b,op,v,0);
    if (op&1024) summary(b,vuse(b,RT));
    return 1;
}
static int vshift(Block *b,uint32_t op,unsigned size,int mode) { // 0 rotate 1 left 2 right 3 arithmetic
    Emit *e=b->e;
    unsigned a=vuse(b,RA),n=vuse(b,RB),bits=8u<<size;
    vmovi8(e,1,bits-1); rrr(e,V_AND,1,n,1);     // the bytes above the count do not matter to ushl
    if (mode>=2) rr(e,V3(V_NEG,size),1,1);
    if (!mode) {
        if (size==2) vsplat(e,2,32); else if (size==1) vsplat(e,2,0x100010); else vmovi8(e,2,8);
        rrr(e,V3(V_SUB,size),2,1,2);
        rrr(e,V3(V_USHL,size),1,a,1); rrr(e,V3(V_USHL,size),2,a,2);
        rrr(e,V_ORR,vdef(b,RT),1,2);
    } else rrr(e,V3(mode==3?V_SSHL:V_USHL,size),vdef(b,RT),a,1);
    return 1;
}
static int saturating(Block *b,uint32_t op,uint32_t v,uint32_t wrap,unsigned size) {
    Emit *e=b->e;
    unsigned a=vuse(b,RA),n=vuse(b,RB);
    rrr(e,V3(v,size),0,a,n); rrr(e,V3(wrap,size),1,a,n);
    rrr(e,V_EOR,1,1,0); w(e,0x6eb0a821u);       // umaxv s1,v1.4s
    w(e,0x1e260022u); w(e,0x7100005fu); w(e,0x1a9f07e3u); // fmov w2,s1; cmp; cset w3,ne
    ldb(e,4,FIELD(vsat)); w(e,0x2a040063u); stb(e,3,FIELD(vsat));
    vmov(e,vdef(b,RT),0);
    b->flags=-1;
    return 1;
}
static int vfloat(Block *b,uint32_t op,const PpuJitOp *ins,int kind) {
    Emit *e=b->e;
    float_mode(b,1);
    unsigned a=kind>=8?0:vuse(b,RA),n=vuse(b,RB),c=kind==4 || kind==5?vuse(b,RC):0;
    uint32_t before=b->map.vdirty;
    unsigned d=vdef(b,RT);
    Stub *s=stub(b,ins,STUB_SLOW); clean_v(s,b,VR+(int)RT,before);
    switch (kind) {
    case 0: rrr(e,V_FADD,0,a,n); break;
    case 1: rrr(e,V_FSUB,0,a,n); break;
    case 2: rrr(e,0x4e20f400u,0,a,n); break;    // fmax
    case 3: rrr(e,0x4ea0f400u,0,a,n); break;    // fmin
    case 4: vmov(e,0,n); rrr(e,V_FMLA,0,a,c); break;
    case 5: rr(e,V_FNEG,0,n); rrr(e,V_FMLA,0,a,c); break;
    case 8: rr(e,0x4e218800u,0,n); break;       // frintn
    case 9: rr(e,0x4ea19800u,0,n); break;       // frintz
    case 10: rr(e,0x4ea18800u,0,n); break;      // frintp
    case 11: rr(e,0x4e219800u,0,n); break;      // frintm
    }
    rrr(e,V_FCMEQ,1,0,0); w(e,0x6eb1a821u); w(e,0x1e260022u); w(e,0x3100045fu); // uminv s1; fmov w2,s1; cmn w2,#1
    leaves(s,bcond(e,C_NE));
    if (kind==5) rr(e,V_FNEG,d,0); else vmov(e,d,0);
    s->back=e->p;
    b->flags=-1;
    return 1;
}
static int vector(Block *b,uint32_t op,const PpuJitOp *ins) {
    Emit *e=b->e;
    unsigned x=op&63,code=op&2047,d;
    switch (x) {
    case 42: { unsigned a=vuse(b,RA),n=vuse(b,RB),c=vuse(b,RC); vmov(e,0,c); rrr(e,V_BSL,0,n,a); vmov(e,vdef(b,RT),0); return 1; }
    case 43: {
        unsigned a=vuse(b,RA),n=vuse(b,RB),c=vuse(b,RC);
        vmovi8(e,2,31); rrr(e,V_AND,2,c,2); vmovi8(e,3,3); rrr(e,V_EOR,2,2,3);
        vmov(e,0,a); vmov(e,1,n); rrr(e,V_TBL2,vdef(b,RT),0,2); return 1;
    }
    case 44: {
        unsigned a=vuse(b,RA),n=vuse(b,RB),k=(op>>6)&15;
        if (!(k&3)) { vext(e,vdef(b,RT),a,n,k); return 1; }
        rev32b(e,0,a); rev32b(e,1,n); vext(e,0,0,1,k); rev32b(e,vdef(b,RT),0); return 1;
    }
    case 34: { unsigned a=vuse(b,RA),n=vuse(b,RB),c=vuse(b,RC); vmov(e,0,c); rrr(e,0x4e609400u,0,a,n); vmov(e,vdef(b,RT),0); return 1; } // mla
    case 46: return vfloat(b,op,ins,4);
    case 47: return vfloat(b,op,ins,5);
    case 6: switch ((op>>6)&15) {
        case 0: case 1: case 2: return vcompare(b,op,V3(V_CMEQ,(op>>6)&3));
        case 8: case 9: case 10: return vcompare(b,op,V3(V_CMHI,(op>>6)&3));
        case 12: case 13: case 14: return vcompare(b,op,V3(V_CMGT,(op>>6)&3));
        case 3: float_mode(b,1); return vcompare(b,op,V_FCMEQ);
        case 7: float_mode(b,1); return vcompare(b,op,V_FCMGE);
        case 11: float_mode(b,1); return vcompare(b,op,V_FCMGT);
        default: return 0;
    }
    }
    unsigned size=(code>>6)&3;
    switch (code) {
    case 0x000: case 0x040: case 0x080: return vbin(b,op,V3(V_ADD,size),0);
    case 0x400: case 0x440: case 0x480: return vbin(b,op,V3(V_SUB,size),0);
    case 0x200: case 0x240: case 0x280: return saturating(b,op,V_UQADD,V_ADD,size);
    case 0x300: case 0x340: case 0x380: return saturating(b,op,V_SQADD,V_ADD,size);
    case 0x600: case 0x640: case 0x680: return saturating(b,op,V_UQSUB,V_SUB,size);
    case 0x700: case 0x740: case 0x780: return saturating(b,op,V_SQSUB,V_SUB,size);
    case 0x002: case 0x042: case 0x082: return vbin(b,op,V3(V_UMAX,size),0);
    case 0x102: case 0x142: case 0x182: return vbin(b,op,V3(V_SMAX,size),0);
    case 0x202: case 0x242: case 0x282: return vbin(b,op,V3(V_UMIN,size),0);
    case 0x302: case 0x342: case 0x382: return vbin(b,op,V3(V_SMIN,size),0);
    case 0x402: case 0x442: case 0x482: return vbin(b,op,V3(V_URHADD,size),0);
    case 0x502: case 0x542: case 0x582: return vbin(b,op,V3(V_SRHADD,size),0);
    case 0x004: case 0x044: case 0x084: return vshift(b,op,size,0);
    case 0x104: case 0x144: case 0x184: return vshift(b,op,size,1);
    case 0x204: case 0x244: case 0x284: return vshift(b,op,size,2);
    case 0x304: case 0x344: case 0x384: return vshift(b,op,size,3);
    case 0x180: { unsigned a=vuse(b,RA),n=vuse(b,RB); rrr(e,V3(V_ADD,2),1,a,n); d=vdef(b,RT); rrr(e,V3(V_CMHI,2),d,a,1); vushr(e,2,d,d,31); return 1; }
    case 0x580: vbin(b,op,V3(V_CMHS,2),0); d=vuse(b,RT); vushr(e,2,d,d,31); return 1;
    case 0x404: return vbin(b,op,V_AND,0);
    case 0x444: return vbin(b,op,V_BIC,0);
    case 0x484: return vbin(b,op,V_ORR,0);
    case 0x4c4: if (RA==RB) { vsplat(e,vdef(b,RT),0); return 1; } return vbin(b,op,V_EOR,0);
    case 0x504: vbin(b,op,V_ORR,0); d=vuse(b,RT); rr(e,V_NOT,d,d); return 1;
    case 0x08c: return vbin(b,op,0x4e803800u,0);
    case 0x18c: return vbin(b,op,0x4e807800u,0);
    case 0x00c: case 0x04c: case 0x10c: case 0x14c: { // merges in guest byte order
        unsigned a=vuse(b,RA),n=vuse(b,RB);
        rev32b(e,0,a); rev32b(e,1,n); rrr(e,(code&0x100?0x4e007800u:0x4e003800u)|(code&0x40?1u<<22:0),0,0,1); rev32b(e,vdef(b,RT),0); return 1;
    }
    case 0x20c: case 0x24c: case 0x28c: { unsigned n=vuse(b,RB),at=size==0?(RA&15)^3:size==1?(RA&7)^1:RA&3; vduplane(e,size,vdef(b,RT),n,at); return 1; }
    case 0x30c: case 0x34c: case 0x38c: {
        uint32_t v=(uint32_t)((int32_t)(op<<11)>>27);
        vsplat(e,vdef(b,RT),size==0?(v&255)*0x01010101u:size==1?(v&65535)*0x10001u:v); return 1;
    }
    case 0x00e: { unsigned a=vuse(b,RA),n=vuse(b,RB); rev32h(e,0,a); rev32h(e,1,n); rrr(e,0x4e001800u,0,0,1); rev32b(e,vdef(b,RT),0); return 1; }
    case 0x04e: { unsigned a=vuse(b,RA),n=vuse(b,RB); rrr(e,0x4e401800u,0,a,n); rev32h(e,vdef(b,RT),0); return 1; }
    case 0x20e: case 0x28e: { unsigned n=vuse(b,RB); rev32b(e,0,n); w(e,(code==0x20e?0x0f08a400u:0x4f08a400u)); rev32h(e,vdef(b,RT),0); return 1; }
    case 0x24e: case 0x2ce: { unsigned n=vuse(b,RB); rev32h(e,0,n); w(e,(code==0x24e?0x0f10a400u:0x4f10a400u)|vdef(b,RT)); return 1; }
    case 0x00a: return vfloat(b,op,ins,0);
    case 0x04a: return vfloat(b,op,ins,1);
    case 0x40a: return vfloat(b,op,ins,2);
    case 0x44a: return vfloat(b,op,ins,3);
    case 0x20a: return vfloat(b,op,ins,8);
    case 0x24a: return vfloat(b,op,ins,9);
    case 0x28a: return vfloat(b,op,ins,10);
    case 0x2ca: return vfloat(b,op,ins,11);
    case 0x30a: case 0x34a: {
        float_mode(b,1);
        unsigned n=vuse(b,RB),k=RA; d=vdef(b,RT);
        if (k) w(e,(code==0x34a?0x4f00e400u:0x6f00e400u)|(64-k)<<16|n<<5|d); else rr(e,code==0x34a?V_SCVTF:V_UCVTF,d,n);
        return 1;
    }
    default: return 0;
    }
}
static int translate(Block *b,const PpuJitOp *ins) {
    uint32_t op=ins->word;
    b->pin_x=b->pin_v=0;
    b->flags=-1; // only a comparison leaves the host flags usable
    unsigned m=op>>26;
    if (m==4) return vector(b,op,ins);
    if (m==59 || m==63) return scalar(b,op,ins);
    if (m==31) {
        unsigned xo=(op>>1)&1023;
        if ((xo&511)==266 || (xo&511)==40 || (xo&511)==233 || (xo&511)==235 || (xo&511)==104 || (xo&511)==8 || (xo&511)==10 ||
            (xo&511)==136 || (xo&511)==138 || (xo&511)==200 || (xo&511)==202 || (xo&511)==232 || (xo&511)==234 || (xo&511)==457 ||
            (xo&511)==459 || (xo&511)==489 || (xo&511)==491) if (xo&512) return 0; // overflow forms
        return vector_transfer(b,op,ins) || integer(b,op,ins) || transfer(b,op,ins);
    }
    return integer(b,op,ins) || transfer(b,op,ins);
}
static void far(Emit *e,PpuJit *j,const uint8_t *to) { uint32_t *at=jump(e); aim(at,j->code.rw+(to-j->code.rx)/4); }
static void set_pc(Emit *e,uint32_t pc) { imm(e,1,pc); stw(e,1,FIELD(pc)); }
static void set_steps(Block *b,unsigned back) { // c->steps as the interpreter would see it
    Emit *e=b->e;
    w(e,0xf9400b40u); w(e,0xcb160000u); w(e,0xd1000000u|back<<10); // ldr x0,[x26,#16]; sub x0,x0,x22; sub x0,x0,#back
    stx(e,0,FIELD(steps));
}
// Leaves the next pc in w1 and in the Ppu, with every register written back.
static int branch(Block *b,const PpuJitOp *ins,uint32_t pc) {
    Emit *e=b->e;
    uint32_t op=ins->word;
    unsigned m=op>>26,bo=RT,bi=RA,xo=(op>>1)&1023;
    b->pin_x=b->pin_v=0;
    if (m==17) return 0;
    if (m==18) {
        uint32_t to=(uint32_t)((int32_t)(op<<6)>>6)&~3u;
        spill(e,&b->map);
        if (op&1) { imm(e,1,(uint64_t)pc+4); stx(e,1,FIELD(lr)); }
        set_pc(e,op&2?to:pc+to); return 1;
    }
    if (m==19 && xo!=16 && xo!=528) return 0;
    int ctr=!(bo&4) && !(m==19 && xo==528),test=!(bo&16),fused=0;
    unsigned cond=0;
    if (test) {
        // A comparison just before leaves its result in the host flags.
        unsigned bit=bi&3;
        if (b->flags==(int)(bi>>2) && bit<3 && !ctr) {
            fused=1;
            cond=bit==0?(b->flags_signed==2?C_MI:b->flags_signed?C_LT:C_LO):bit==1?(b->flags_signed?C_GT:C_HI):C_EQ; // 2: fcmp, where unordered is none of the three
            if (!(bo&8)) cond^=1;
        } else use_cr(b,0);
    }
    spill(e,&b->map);
    if (m==16) { uint32_t to=(uint32_t)(int32_t)(int16_t)op&~3u; imm(e,1,op&2?to:pc+to); }
    else {
        ldx(e,1,xo==16?FIELD(lr):FIELD(ctr));
        if (xo==16) { // LR zero is the return sentinel: the handler reports it
            Stub *s=stub(b,ins,STUB_CONTROL);
            memset(&s->map,0,sizeof s->map);
            leaves(s,e->p); w(e,0xb4000001u);
        }
        w(e,0x121e7421u);                       // and w1,w1,#~3
    }
    if (op&1) { imm(e,2,(uint64_t)pc+4); stx(e,2,FIELD(lr)); }
    imm(e,2,pc+4);
    if (ctr) {
        ldx(e,3,FIELD(ctr)); w(e,0xf1000463u); stx(e,3,FIELD(ctr)); // subs x3,x3,#1
        w(e,0x1a800000u|2<<16|(bo&2?C_EQ:C_NE)<<12|1<<5|1);
    }
    if (test) {
        if (!fused) {
            if (b->map.cr) w(e,0x72000000u|((bi+1)&31)<<16|27<<5|31); // tst w27,#bit
            w(e,0x1a800000u|2<<16|(bo&8?C_NE:C_EQ)<<12|1<<5|1);
        } else w(e,0x1a800000u|2<<16|cond<<12|1<<5|1);
    }
    stw(e,1,FIELD(pc));
    return 1;
}
static void stubs(Block *b,PpuJit *j) {
    Emit *e=b->e;
    for (unsigned i=0;i<b->stubs;i++) {
        Stub *s=b->stub+i;
        for (unsigned k=0;k<s->sites;k++) aim(s->from[k],e->p);
        uint32_t *resume=NULL;
        if (s->kind!=STUB_FAIL) {
            spill(e,&s->map);
            if (s->kind==STUB_CONTROL) set_pc(e,s->pc); // control handlers read pc
            invoke(e,s->op);
            resume=cbnz(e,0);
        }
        if (s->kind==STUB_CONTROL) { ldw(e,1,FIELD(pc)); far(e,j,j->dispatch); aim(resume,e->p); }
        else if (resume) { reload(e,&s->map); aim(jump(e),s->back); aim(resume,e->p); }
        if (s->mode) { w(e,0xaa0003e8u); ldx(e,0,FIELD(host_scalar_mode)); w(e,0xd51b4400u); w(e,0xaa0803e0u); }
        set_pc(e,s->pc);
        w(e,0x910002d6u|(unsigned)s->refund<<10); // give back what did not run
        far(e,j,j->leave);
    }
}
static int prepare(PpuJit *j) {
    code_create(&j->code,CODE_BYTES);
    if (j->code.failure || !code_writable(&j->code)) return 0;
    Emit code={j->code.rw},*e=&code;
    // enter(ppu, entry, table, context)
    w(e,0xd503245fu);
    w(e,0xa9ba7bfdu);                            // stp x29,x30,[sp,#-96]!
    w(e,0xa90153f3u); w(e,0xa9025bf5u); w(e,0xa90363f7u); w(e,0xa9046bf9u); w(e,0xa90573fbu); // x19-x28
    w(e,0xaa0003f3u); ldx(e,20,FIELD(map));
    w(e,0xf9400076u); w(e,0xaa0203f7u);          // ldr x22,[x3]; mov x23,x2
    imm(e,4,offsetof(GuestMap,code)); w(e,0xf8646a98u); // ldr x24,[x20,x4]
    imm(e,4,offsetof(GuestMap,version)); w(e,0xf8646a9du); // ldr x29,[x20,x4]
    w(e,0xaa0303fau);                            // x26=context
    w(e,0xaa0103f0u); w(e,0xd61f0200u);
    j->leave=j->code.rx+4*(e->p-j->code.rw);
    w(e,0xf9000356u);                            // str x22,[x26]
    w(e,0xa94153f3u); w(e,0xa9425bf5u); w(e,0xa94363f7u); w(e,0xa9446bf9u); w(e,0xa94573fbu);
    w(e,0xa8c67bfdu); w(e,0xd65f03c0u);
    j->dispatch=j->code.rx+4*(e->p-j->code.rw);
    w(e,0x53023c22u);                            // ubfx w2,w1,#2,#14
    w(e,0x8b2252e2u);                            // add x2,x23,w2,uxtw #4
    w(e,0x29401043u);                            // ldp w3,w4,[x2]
    w(e,0x6b01007fu); uint32_t *miss=bcond(e,C_NE);
    w(e,0x530c7c26u); w(e,0xb8667ba6u);          // lsr w6,w1,#12; ldr w6,[x29,x6,lsl #2]
    w(e,0x6b06009fu); uint32_t *stale=bcond(e,C_NE);
    w(e,0xf9400450u); w(e,0xd61f0200u);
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
PpuJit *ppu_jit_create(void) {
    if (!code_supported()) return NULL;
    PpuJit *j=calloc(1,sizeof *j);
    if (!j) return NULL;
    j->info.backend="arm64";
    prepare(j);
    j->info.failure=j->code.failure;
    j->info.result=j->code.result;
    return j;
}
void ppu_jit_destroy(PpuJit *j) { if (j) { code_destroy(&j->code); free(j); } }
void ppu_jit_reset(PpuJit *j) { if (j) { j->code.used=j->base; ++j->info.resets; } }
uint32_t ppu_jit_enter(PpuJit *j,Ppu *c,void *entry,const PpuEntryPoint *table,PpuJitContext *context) { return j->enter(c,entry,table,context); }
static int changes_mode(uint32_t op) { // FPSCR rounding or VSCR[NJ]
    unsigned xo=(op>>1)&1023;
    return (op>>26==63 && (xo==711 || xo==134 || xo==70 || xo==38)) || (op>>26==4 && (op&2047)==0x644);
}
static int reads_time(uint32_t op) { unsigned xo=(op>>1)&1023; return op>>26==31 && (xo==371 || xo==339) && (RB<<5|RA)>=268; }

static void count_call(Emit *e) { w(e,0xf9400740u); w(e,0x91000400u); w(e,0xf9000740u); } // ldr x0,[x26,#8]; add; str
static void fresh(Block *b) { memset(b->xhome,-1,sizeof b->xhome); memset(b->vhome,-1,sizeof b->vhome); b->defer=-1; b->live=255; }
static void through_handler(Block *b,const PpuJitOp *op) {
    Emit *e=b->e;
    spill(e,&b->map); forget(b);
    float_mode(b,op->word>>26==4);
    if (reads_time(op->word)) set_steps(b,b->count);
    count_call(e);
    invoke(e,op);
    leaves(stub(b,op,STUB_FAIL),cbnz(e,0));
}
void *ppu_jit_compile(PpuJit *j,uint32_t pc,const PpuJitOp *ops,unsigned count,int control) {
    if (!j || !j->enter || j->code.failure || ppu_jit_full(j) || !code_writable(&j->code)) return NULL;
    static Block block; // compilation happens on the emulation thread
    Block *b=&block;
    size_t first=j->code.used;
    Emit code={j->code.rw+first},*e=&code;
    memset(b,0,offsetof(Block,stub));
    fresh(b);
    unsigned body=count-(unsigned)control,inlined=0,called=0;
    for (unsigned i=0;i<body;i++) if (changes_mode(ops[i].word) && i+1<count) { count=body=i+1; control=0; }
    b->e=e; b->pc=pc; b->count=count; b->ops=ops; b->body=body;
    forget(b);
    w(e,0xd503249fu);                            // bti j
    w(e,0xf10002d6u|count<<10);
    uint32_t *spent=bcond(e,C_LT);
    for (unsigned i=0;i<body;i++) {
        b->index=i;
        if (translate(b,ops+i)) { ++inlined; continue; }
        through_handler(b,ops+i);
        ++called;
    }
    b->index=body;
    uint32_t at=pc+4*body;
    float_mode(b,0);
    if (!control) {
        spill(e,&b->map); set_pc(e,at);
        if (changes_mode(ops[body-1].word)) { w(e,0x52800000u); far(e,j,j->leave); }
        else far(e,j,j->dispatch);
    } else if (branch(b,ops+body,at)) { ++inlined; far(e,j,j->dispatch); }
    else {
        spill(e,&b->map); forget(b);
        set_pc(e,at);
        set_steps(b,1);
        count_call(e);
        invoke(e,ops+body);
        leaves(stub(b,ops+body,STUB_FAIL),cbnz(e,0));
        // A system call may have parked or switched the guest thread.
        w(e,0x52800000u|PPU_JIT_SERVICE<<5);
        far(e,j,j->leave);
        ++called;
    }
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
    j->info.called+=called;
    return j->code.rx+4*first;
}

#include "ppu_region.inc"
