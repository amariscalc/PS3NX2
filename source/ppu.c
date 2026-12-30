// SPDX-License-Identifier: MIT
// Cell PPU interpreter. One handler per instruction, shared by single stepping
// and by the predecoded block cache in ppu_cache.c.
#include "platform.h"
#include "ppu.h"
#include "host_lock.h"
#include <math.h>
#include <string.h>

#define RT ((op>>21)&31)
#define RA ((op>>16)&31)
#define RB ((op>>11)&31)
#define RC ((op>>6)&31)
#define G(n) (c->gpr[n])
#define UIMM (op&0xffff)
#define SIMM ((uint64_t)(int64_t)(int16_t)(op&0xffff))
#define BASE (RA?G(RA):0)
#define OP(name) static PpuStatus op_##name(Ppu *c,uint32_t op)
#define NEXT return PPU_OK

void ppu_init(Ppu *cpu, uint8_t *memory, size_t size, uint32_t entry) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->memory = memory;
    cpu->size = size;
    cpu->pc = entry;
    cpu->vnj = 1;
}

// Byte order helpers. memcpy compiles to a single load or store.
static inline uint32_t swap32(uint32_t v) { return __builtin_bswap32(v); }
static inline uint64_t swap64(uint64_t v) { return __builtin_bswap64(v); }
static inline uint64_t load_be(const uint8_t *p,unsigned n) {
    uint16_t h; uint32_t w; uint64_t d;
    switch (n) {
    case 1: return *p;
    case 2: memcpy(&h,p,2); return __builtin_bswap16(h);
    case 4: memcpy(&w,p,4); return swap32(w);
    default: memcpy(&d,p,8); return swap64(d);
    }
}
static inline void store_be(uint8_t *p,uint64_t v,unsigned n) {
    uint16_t h; uint32_t w; uint64_t d;
    switch (n) {
    case 1: *p=(uint8_t)v; break;
    case 2: h=__builtin_bswap16((uint16_t)v); memcpy(p,&h,2); break;
    case 4: w=swap32((uint32_t)v); memcpy(p,&w,4); break;
    default: d=swap64(v); memcpy(p,&d,8); break;
    }
}

static inline void release_line(Ppu *c,uint64_t a) {
    if (c->reserved_bytes && (uint32_t)(c->reservation>>7)==(uint32_t)(a>>7)) c->reserved_bytes=0;
}
// Called after every guest store of up to 16 bytes.
static inline PpuStatus stored(Ppu *c,uint64_t a,unsigned n) {
    release_line(c,a);
    if (((a^(a+n-1))>>7)&1) release_line(c,a+n-1);
    if (c->map) {
        uint32_t x=(uint32_t)a>>CODE_SHIFT,y=(uint32_t)(a+n-1)>>CODE_SHIFT;
        if (c->map->code[x]|c->map->code[y]) {
            guest_map_touch(c->map,(uint32_t)a,n);
            return PPU_REDECODE;
        }
    }
    return PPU_OK;
}
void ppu_dirty(Ppu *c,uint64_t a,size_t n) {
    if (!n) return;
    if ((uint32_t)c->reservation+127>=(uint32_t)a && (uint32_t)c->reservation<(uint32_t)a+n+127)
        c->reserved_bytes=0;
    if (c->map) guest_map_touch(c->map,(uint32_t)a,n);
}
PpuStatus ppu_read32(const Ppu *cpu, uint64_t address, uint32_t *value) {
    const uint8_t *p=value && !(address&3)?ppu_at(cpu,address,4):NULL;
    if (!p) return PPU_BAD_ADDRESS;
    *value=(uint32_t)load_be(p,4);
    return PPU_OK;
}
PpuStatus ppu_write32(Ppu *cpu, uint64_t address, uint32_t value) {
    uint8_t *p=address&3?NULL:ppu_at(cpu,address,4);
    if (!p) return PPU_BAD_ADDRESS;
    store_be(p,value,4);
    stored(cpu,address,4);
    return PPU_OK;
}

static inline PpuStatus rd(Ppu *c,uint64_t a,unsigned n,uint64_t *v) {
    const uint8_t *p=ppu_at(c,a,n);
    if (__builtin_expect(p!=NULL,1)) { *v=load_be(p,n); return PPU_OK; }
    if (n==4 && c->io && (uint32_t)a>=0xe0000000u) {
        uint32_t w=0;
        PpuStatus rc=c->io(c,(uint32_t)a,0,&w);
        *v=w;
        return rc;
    }
    return PPU_BAD_ADDRESS;
}
static inline PpuStatus wr(Ppu *c,uint64_t a,unsigned n,uint64_t v) {
    uint8_t *p=ppu_at(c,a,n);
    if (__builtin_expect(p!=NULL,1)) { store_be(p,v,n); return stored(c,a,n); }
    if (n==4 && c->io && (uint32_t)a>=0xe0000000u) {
        uint32_t w=(uint32_t)v;
        return c->io(c,(uint32_t)a,1,&w);
    }
    return PPU_BAD_ADDRESS;
}

static inline void compare(Ppu *c,unsigned field,int lt,int gt) {
    unsigned shift=28-4*field;
    c->cr=(c->cr&~(15u<<shift))|(((lt?8u:gt?4u:2u)|c->so)<<shift);
}
static inline void record(Ppu *c,uint64_t v) { compare(c,0,(int64_t)v<0,(int64_t)v>0); }
#define RECORD(v) do { if (op&1) record(c,v); } while (0)
static inline void overflow(Ppu *c,uint32_t op,int o) {
    if (op&1024) { c->ov=(uint8_t)o; c->so|=(uint8_t)o; }
}

// Immediate arithmetic and logic
OP(addi) { G(RT)=BASE+SIMM; NEXT; }
OP(addis) { G(RT)=BASE+(SIMM<<16); NEXT; }
OP(addic) { uint64_t a=G(RA),r=a+SIMM; c->ca=r<a; G(RT)=r; if (op>>26==13) record(c,r); NEXT; }
OP(subfic) { uint64_t a=G(RA); G(RT)=SIMM-a; c->ca=SIMM>=a; NEXT; }
OP(mulli) { G(RT)=G(RA)*SIMM; NEXT; }
OP(ori) { G(RA)=G(RT)|UIMM; NEXT; }
OP(oris) { G(RA)=G(RT)|((uint64_t)UIMM<<16); NEXT; }
OP(xori) { G(RA)=G(RT)^UIMM; NEXT; }
OP(xoris) { G(RA)=G(RT)^((uint64_t)UIMM<<16); NEXT; }
OP(andi) { record(c,G(RA)=G(RT)&UIMM); NEXT; }
OP(andis) { record(c,G(RA)=G(RT)&((uint64_t)UIMM<<16)); NEXT; }
OP(cmpi) {
    int64_t a=(int64_t)G(RA),b=(int64_t)SIMM;
    if (!(RT&1)) a=(int32_t)a;
    compare(c,RT>>2,a<b,a>b); NEXT;
}
OP(cmpli) {
    uint64_t a=G(RA),b=UIMM;
    if (!(RT&1)) a=(uint32_t)a;
    compare(c,RT>>2,a<b,a>b); NEXT;
}
OP(cmp) {
    int64_t a=(int64_t)G(RA),b=(int64_t)G(RB);
    if (!(RT&1)) { a=(int32_t)a; b=(int32_t)b; }
    compare(c,RT>>2,a<b,a>b); NEXT;
}
OP(cmpl) {
    uint64_t a=G(RA),b=G(RB);
    if (!(RT&1)) { a=(uint32_t)a; b=(uint32_t)b; }
    compare(c,RT>>2,a<b,a>b); NEXT;
}

// Register arithmetic. OE is bit 1024, record is bit 1.
static inline void sum(Ppu *c,uint32_t op,uint64_t a,uint64_t b,unsigned carry,int save) {
    uint64_t r=a+b+carry;
    if (save) c->ca=r<a || (carry && r==a);
    overflow(c,op,(int)((~(a^b)&(a^r))>>63));
    G(RT)=r;
    RECORD(r);
}
OP(add) { sum(c,op,G(RA),G(RB),0,0); NEXT; }
OP(addc) { sum(c,op,G(RA),G(RB),0,1); NEXT; }
OP(adde) { sum(c,op,G(RA),G(RB),c->ca,1); NEXT; }
OP(addze) { sum(c,op,G(RA),0,c->ca,1); NEXT; }
OP(addme) { sum(c,op,G(RA),UINT64_MAX,c->ca,1); NEXT; }
OP(subf) { sum(c,op,~G(RA),G(RB),1,0); NEXT; }
OP(subfc) { sum(c,op,~G(RA),G(RB),1,1); NEXT; }
OP(subfe) { sum(c,op,~G(RA),G(RB),c->ca,1); NEXT; }
OP(subfze) { sum(c,op,~G(RA),0,c->ca,1); NEXT; }
OP(subfme) { sum(c,op,~G(RA),UINT64_MAX,c->ca,1); NEXT; }
OP(neg) { sum(c,op,~G(RA),0,1,0); NEXT; }
OP(mullw) {
    int64_t v=(int64_t)(int32_t)G(RA)*(int32_t)G(RB);
    overflow(c,op,v!=(int32_t)v);
    G(RT)=(uint64_t)v; RECORD((uint64_t)v); NEXT;
}
OP(mulld) {
    __extension__ __int128 v=(__int128)(int64_t)G(RA)*(int64_t)G(RB);
    overflow(c,op,v!=(int64_t)v);
    G(RT)=(uint64_t)v; RECORD(G(RT)); NEXT;
}
OP(mulhw) { G(RT)=(uint64_t)(((int64_t)(int32_t)G(RA)*(int32_t)G(RB))>>32); RECORD(G(RT)); NEXT; }
OP(mulhwu) { G(RT)=((uint64_t)(uint32_t)G(RA)*(uint32_t)G(RB))>>32; RECORD(G(RT)); NEXT; }
OP(mulhd) {
    __extension__ __int128 v=(__int128)(int64_t)G(RA)*(int64_t)G(RB);
    G(RT)=(uint64_t)(v>>64); RECORD(G(RT)); NEXT;
}
OP(mulhdu) {
    __extension__ unsigned __int128 v=(unsigned __int128)G(RA)*G(RB);
    G(RT)=(uint64_t)(v>>64); RECORD(G(RT)); NEXT;
}
// The result of an overflowing divide is undefined. RPCS3 returns zero.
OP(divw) {
    int32_t a=(int32_t)G(RA),b=(int32_t)G(RB);
    int bad=!b || (a==INT32_MIN && b==-1);
    overflow(c,op,bad);
    G(RT)=bad?0:(uint32_t)(a/b); RECORD(G(RT)); NEXT;
}
OP(divwu) {
    uint32_t a=(uint32_t)G(RA),b=(uint32_t)G(RB);
    overflow(c,op,!b);
    G(RT)=b?a/b:0; RECORD(G(RT)); NEXT;
}
OP(divd) {
    int64_t a=(int64_t)G(RA),b=(int64_t)G(RB);
    int bad=!b || (a==INT64_MIN && b==-1);
    overflow(c,op,bad);
    G(RT)=bad?0:(uint64_t)(a/b); RECORD(G(RT)); NEXT;
}
OP(divdu) {
    uint64_t a=G(RA),b=G(RB);
    overflow(c,op,!b);
    G(RT)=b?a/b:0; RECORD(G(RT)); NEXT;
}

#define LOGIC(name,expr) OP(name) { uint64_t s=G(RT),b=G(RB),v=(expr); (void)b; G(RA)=v; RECORD(v); NEXT; }
LOGIC(and,s&b) LOGIC(andc,s&~b) LOGIC(or,s|b) LOGIC(orc,s|~b) LOGIC(xor,s^b)
LOGIC(nor,~(s|b)) LOGIC(nand,~(s&b)) LOGIC(eqv,~(s^b))
LOGIC(extsb,(uint64_t)(int64_t)(int8_t)s) LOGIC(extsh,(uint64_t)(int64_t)(int16_t)s)
LOGIC(extsw,(uint64_t)(int64_t)(int32_t)s)
LOGIC(cntlzw,(uint32_t)s?(unsigned)__builtin_clz((uint32_t)s):32u)
LOGIC(cntlzd,s?(unsigned)__builtin_clzll(s):64u)
LOGIC(slw,b&32?0:(uint32_t)((uint32_t)s<<(b&31)))
LOGIC(srw,b&32?0:(uint32_t)s>>(b&31))
LOGIC(sld,b&64?0:s<<(b&63))
LOGIC(srd,b&64?0:s>>(b&63))
static uint64_t shift_word(Ppu *c,uint64_t s,unsigned n) {
    int64_t v=(int32_t)s;
    if (n>31) { c->ca=v<0; return v<0?UINT64_MAX:0; }
    c->ca=v<0 && ((uint32_t)s&((1u<<n)-1));
    return (uint64_t)(v>>n);
}
static uint64_t shift_double(Ppu *c,uint64_t s,unsigned n) {
    int64_t v=(int64_t)s;
    if (n>63) { c->ca=v<0; return v<0?UINT64_MAX:0; }
    c->ca=v<0 && (s&((UINT64_C(1)<<n)-1));
    return (uint64_t)(v>>n);
}
LOGIC(sraw,shift_word(c,s,(unsigned)b&63))
LOGIC(srawi,shift_word(c,s,RB))
LOGIC(srad,shift_double(c,s,(unsigned)b&127))
LOGIC(sradi,shift_double(c,s,RB|((op&2)<<4)))

static inline uint64_t rol64(uint64_t v,unsigned n) { return n?(v<<n)|(v>>(64-n)):v; }
static inline uint64_t mask64(unsigned mb,unsigned me) {
    uint64_t a=UINT64_MAX>>mb,b=UINT64_MAX<<(63-me);
    return mb<=me?a&b:a|b;
}
static inline uint64_t rol32(uint64_t v,unsigned n) {
    uint64_t d=(uint32_t)v;
    return rol64(d|(d<<32),n);
}
OP(rlwinm) { uint64_t v=rol32(G(RT),RB)&mask64(32+RC,32+((op>>1)&31)); G(RA)=v; RECORD(v); NEXT; }
OP(rlwnm) { uint64_t v=rol32(G(RT),(unsigned)G(RB)&31)&mask64(32+RC,32+((op>>1)&31)); G(RA)=v; RECORD(v); NEXT; }
OP(rlwimi) {
    uint64_t m=mask64(32+RC,32+((op>>1)&31)),v=(rol32(G(RT),RB)&m)|(G(RA)&~m);
    G(RA)=v; RECORD(v); NEXT;
}
#define SH6 (RB|((op&2)<<4))
#define MB6 (RC|(op&32))
OP(rldicl) { uint64_t v=rol64(G(RT),SH6)&mask64(MB6,63); G(RA)=v; RECORD(v); NEXT; }
OP(rldicr) { uint64_t v=rol64(G(RT),SH6)&mask64(0,MB6); G(RA)=v; RECORD(v); NEXT; }
OP(rldic) { uint64_t v=rol64(G(RT),SH6)&mask64(MB6,63-SH6); G(RA)=v; RECORD(v); NEXT; }
OP(rldimi) {
    uint64_t m=mask64(MB6,63-SH6),v=(rol64(G(RT),SH6)&m)|(G(RA)&~m);
    G(RA)=v; RECORD(v); NEXT;
}
OP(rldcl) { uint64_t v=rol64(G(RT),(unsigned)G(RB)&63)&mask64(MB6,63); G(RA)=v; RECORD(v); NEXT; }
OP(rldcr) { uint64_t v=rol64(G(RT),(unsigned)G(RB)&63)&mask64(0,MB6); G(RA)=v; RECORD(v); NEXT; }

// Condition register and special registers
#define CRB(n) ((c->cr>>(31-(n)))&1)
#define CROP(name,expr) OP(name) { \
    unsigned a=CRB(RA),b=CRB(RB),bit=31-RT; \
    c->cr=(c->cr&~(1u<<bit))|(((unsigned)(expr)&1)<<bit); NEXT; }
CROP(crand,a&b) CROP(crandc,a&~b) CROP(cror,a|b) CROP(crorc,a|~b)
CROP(crxor,a^b) CROP(crnor,~(a|b)) CROP(crnand,~(a&b)) CROP(creqv,~(a^b))
OP(mcrf) {
    unsigned v=(c->cr>>(28-4*(RA>>2)))&15,s=28-4*(RT>>2);
    c->cr=(c->cr&~(15u<<s))|(v<<s); NEXT;
}
OP(mfcr) { G(RT)=c->cr; NEXT; }
OP(mtcrf) {
    uint32_t m=0;
    for (unsigned i=0;i<8;i++) if (op&(0x1000u<<i)) m|=15u<<(4*i);
    c->cr=(c->cr&~m)|((uint32_t)G(RT)&m); NEXT;
}
static uint64_t timebase(Ppu *c) { return c->timebase?c->timebase(c):c->steps; }
OP(mfspr) {
    switch (RA|(RB<<5)) {
    case 1: G(RT)=(uint64_t)c->so<<31|(uint64_t)c->ov<<30|(uint64_t)c->ca<<29|c->xer_count; NEXT;
    case 8: G(RT)=c->lr; NEXT;
    case 9: G(RT)=c->ctr; NEXT;
    case 256: G(RT)=c->vrsave; NEXT;
    case 268: G(RT)=timebase(c); NEXT;
    case 269: G(RT)=timebase(c)>>32; NEXT;
    default: return PPU_UNSUPPORTED;
    }
}
OP(mtspr) {
    uint64_t v=G(RT);
    switch (RA|(RB<<5)) {
    case 1: c->so=(v>>31)&1; c->ov=(v>>30)&1; c->ca=(v>>29)&1; c->xer_count=v&127; NEXT;
    case 8: c->lr=v; NEXT;
    case 9: c->ctr=v; NEXT;
    case 256: c->vrsave=(uint32_t)v; NEXT;
    default: return PPU_UNSUPPORTED;
    }
}

// Control flow. pc holds the address of the branch itself.
static inline int taken(Ppu *c,uint32_t op,int count) {
    unsigned bo=RT;
    int ctr=1;
    if (count && !(bo&4)) { --c->ctr; ctr=(c->ctr!=0)!=!!(bo&2); }
    return ctr && ((bo&16) || CRB(RA)==((bo>>3)&1));
}
OP(b) {
    uint32_t to=(uint32_t)((int32_t)(op<<6)>>6)&~3u;
    if (op&1) c->lr=c->pc+4;
    c->pc=op&2?to:c->pc+to; NEXT;
}
OP(bc) {
    int go=taken(c,op,1);
    uint32_t to=(uint32_t)SIMM&~3u;
    if (op&1) c->lr=c->pc+4;
    c->pc=go?(op&2?to:c->pc+to):c->pc+4; NEXT;
}
OP(bclr) {
    int go=taken(c,op,1);
    uint64_t to=c->lr;
    // LR 0 is the return sentinel of a guest entry point.
    if (go && !to) { ++c->steps; return PPU_STOP; }
    if (op&1) c->lr=c->pc+4;
    c->pc=go?(uint32_t)to&~3u:c->pc+4; NEXT;
}
OP(bcctr) {
    int go=taken(c,op,0);
    if (op&1) c->lr=c->pc+4;
    c->pc=go?(uint32_t)c->ctr&~3u:c->pc+4; NEXT;
}
OP(sc) {
    if (op!=0x44000002u || !c->syscall_fn) return PPU_UNSUPPORTED;
    c->reserved_bytes=0;
    uint32_t at=c->pc;
    PpuStatus rc=c->syscall_fn(c);
    if (rc==PPU_STOP) ++c->steps;
    // A service may redirect the caller, for example into a guest callback.
    if (rc==PPU_OK && c->pc==at) c->pc=at+4;
    return rc;
}
static int trapped(unsigned to,int64_t a,int64_t b) {
    return (to&16 && a<b) || (to&8 && a>b) || (to&4 && a==b) ||
           (to&2 && (uint64_t)a<(uint64_t)b) || (to&1 && (uint64_t)a>(uint64_t)b);
}
OP(twi) { return trapped(RT,(int32_t)G(RA),(int64_t)SIMM)?PPU_TRAP:PPU_OK; }
OP(tdi) { return trapped(RT,(int64_t)G(RA),(int64_t)SIMM)?PPU_TRAP:PPU_OK; }
OP(tw) { return trapped(RT,(int32_t)G(RA),(int32_t)G(RB))?PPU_TRAP:PPU_OK; }
OP(td) { return trapped(RT,(int64_t)G(RA),(int64_t)G(RB))?PPU_TRAP:PPU_OK; }

// Loads and stores. RA is written back only after a successful access.
#define EA_D (BASE+SIMM)
#define EA_DS (BASE+(SIMM&~UINT64_C(3)))
#define EA_X (BASE+G(RB))
#define LOAD(name,ea,n,conv) OP(name) { \
    uint64_t v,a=(ea); PpuStatus rc=rd(c,a,n,&v); \
    if (rc) return rc; \
    G(RT)=(uint64_t)(conv); NEXT; }
#define LOADU(name,ea,n,conv) OP(name) { \
    if (!RA || RA==RT) return PPU_UNSUPPORTED; \
    uint64_t v,a=(ea); PpuStatus rc=rd(c,a,n,&v); \
    if (rc) return rc; \
    G(RT)=(uint64_t)(conv); G(RA)=a; NEXT; }
#define STORE(name,ea,n,val) OP(name) { return wr(c,(ea),n,(val)); }
#define STOREU(name,ea,n,val) OP(name) { \
    if (!RA) return PPU_UNSUPPORTED; \
    uint64_t a=(ea); PpuStatus rc=wr(c,a,n,(val)); \
    if (rc && rc!=PPU_REDECODE) return rc; \
    G(RA)=a; return rc; }
#define LOADS(n,bytes,conv) LOAD(n,EA_D,bytes,conv) LOADU(n##u,EA_D,bytes,conv) \
    LOAD(n##x,EA_X,bytes,conv) LOADU(n##ux,EA_X,bytes,conv)
#define STORES(n,bytes,val) STORE(n,EA_D,bytes,val) STOREU(n##u,EA_D,bytes,val) \
    STORE(n##x,EA_X,bytes,val) STOREU(n##ux,EA_X,bytes,val)
LOADS(lbz,1,v) LOADS(lhz,2,v) LOADS(lha,2,(int64_t)(int16_t)v) LOADS(lwz,4,v)
STORES(stb,1,G(RT)) STORES(sth,2,G(RT)) STORES(stw,4,G(RT))
LOAD(ld,EA_DS,8,v) LOADU(ldu,EA_DS,8,v) LOAD(ldx,EA_X,8,v) LOADU(ldux,EA_X,8,v)
LOAD(lwa,EA_DS,4,(int64_t)(int32_t)v) LOAD(lwax,EA_X,4,(int64_t)(int32_t)v)
LOADU(lwaux,EA_X,4,(int64_t)(int32_t)v)
STORE(std,EA_DS,8,G(RT)) STOREU(stdu,EA_DS,8,G(RT)) STORE(stdx,EA_X,8,G(RT)) STOREU(stdux,EA_X,8,G(RT))
LOAD(lhbrx,EA_X,2,__builtin_bswap16((uint16_t)v)) LOAD(lwbrx,EA_X,4,swap32((uint32_t)v))
LOAD(ldbrx,EA_X,8,swap64(v))
STORE(sthbrx,EA_X,2,__builtin_bswap16((uint16_t)G(RT))) STORE(stwbrx,EA_X,4,swap32((uint32_t)G(RT)))
STORE(stdbrx,EA_X,8,swap64(G(RT)))

OP(lmw) {
    uint64_t a=EA_D;
    if (!ppu_at(c,a,4*(32-RT))) return PPU_BAD_ADDRESS;
    for (unsigned r=RT;r<32;r++,a+=4) { uint64_t v=0; rd(c,a,4,&v); G(r)=v; }
    NEXT;
}
OP(stmw) {
    uint64_t a=EA_D;
    PpuStatus rc=PPU_OK;
    if (!ppu_at(c,a,4*(32-RT))) return PPU_BAD_ADDRESS;
    for (unsigned r=RT;r<32;r++,a+=4) if (wr(c,a,4,G(r))) rc=PPU_REDECODE;
    return rc;
}
static PpuStatus string_load(Ppu *c,uint32_t op,uint64_t a,unsigned n) {
    const uint8_t *p=ppu_at(c,a,n);
    if (n && !p) return PPU_BAD_ADDRESS;
    for (unsigned r=RT,i=0;i<n;r=(r+1)&31,i+=4) {
        uint32_t v=0;
        for (unsigned j=0;j<4;j++) v=(v<<8)|(i+j<n?p[i+j]:0);
        G(r)=v;
    }
    NEXT;
}
static PpuStatus string_store(Ppu *c,uint32_t op,uint64_t a,unsigned n) {
    if (!n) return PPU_OK;
    if (!ppu_at(c,a,n)) return PPU_BAD_ADDRESS;
    PpuStatus rc=PPU_OK;
    for (unsigned i=0;i<n;i++)
        if (wr(c,a+i,1,G((RT+i/4)&31)>>(24-8*(i&3)))) rc=PPU_REDECODE;
    return rc;
}
OP(lswi) { return string_load(c,op,BASE,RB?RB:32); }
OP(lswx) { return string_load(c,op,EA_X,c->xer_count); }
OP(stswi) { return string_store(c,op,BASE,RB?RB:32); }
OP(stswx) { return string_store(c,op,EA_X,c->xer_count); }

// Reservations compare by value under the lock that SPU line commands take.
static PpuStatus reserve(Ppu *c,uint32_t op,unsigned n) {
    uint64_t a=EA_X,v=0;
    if ((a&(n-1)) || !ppu_at(c,a,n)) return PPU_BAD_ADDRESS;
    rd(c,a,n,&v);
    G(RT)=v;
    c->reservation=(uint32_t)a;
    c->reserved_bytes=n;
    c->reserved_value=v;
    NEXT;
}
static PpuStatus conditional(Ppu *c,uint32_t op,unsigned n) {
    uint64_t a=EA_X;
    if ((a&(n-1)) || !ppu_at(c,a,n)) return PPU_BAD_ADDRESS;
    int ok=c->reserved_bytes==n && c->reservation==(uint32_t)a;
    c->reserved_bytes=0;
    c->cr=(c->cr&0x0fffffffu)|((ok?2u:0u)|c->so)<<28;
    if (!ok) return PPU_OK;
    if (c->io && a>=0xe0000000u) return wr(c,a,n,G(RT));
    uint8_t *p=ppu_at(c,a,n);
    uint32_t *line=line_lock((uint32_t)a);
    if (n==4) { uint32_t old=swap32((uint32_t)c->reserved_value); ok=__atomic_compare_exchange_n((uint32_t*)(void*)p,&old,swap32((uint32_t)G(RT)),0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED); }
    else { uint64_t old=swap64(c->reserved_value); ok=__atomic_compare_exchange_n((uint64_t*)(void*)p,&old,swap64(G(RT)),0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED); }
    line_unlock(line);
    if (!ok) { c->cr&=~0x20000000u; return PPU_OK; }
    return stored(c,a,n);
}
// sync, lwsync, eieio and isync order accesses that other emulation threads see.
PpuStatus ppu_barrier(Ppu *c,uint32_t op) { (void)c; (void)op; __atomic_thread_fence(__ATOMIC_SEQ_CST); NEXT; }
OP(lwarx) { return reserve(c,op,4); }
OP(ldarx) { return reserve(c,op,8); }
OP(stwcx) { return op&1?conditional(c,op,4):PPU_UNSUPPORTED; }
OP(stdcx) { return op&1?conditional(c,op,8):PPU_UNSUPPORTED; }
OP(dcbz) {
    uint64_t a=EA_X&~UINT64_C(127);
    uint8_t *p=ppu_at(c,a,128);
    if (!p) return PPU_BAD_ADDRESS;
    memset(p,0,128);
    return stored(c,a,128);
}
// Barriers and cache hints. Guest execution is serialized on one host thread,
// and stores already retire predecoded code, so icbi has nothing left to do.
OP(nop) { (void)c; (void)op; NEXT; }

#include "ppu_fpu.inc"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#include "ppu_vmx.inc"
#pragma GCC diagnostic pop

static PpuFn decode31(uint32_t op) {
    unsigned xo=(op>>1)&1023;
    // XO-form arithmetic ignores the OE bit.
    switch (xo&511) {
    case 8: return op_subfc;
    case 10: return op_addc;
    case 40: return op_subf;
    case 104: return op_neg;
    case 136: return op_subfe;
    case 138: return op_adde;
    case 200: return op_subfze;
    case 202: return op_addze;
    case 232: return op_subfme;
    case 233: return op_mulld;
    case 234: return op_addme;
    case 235: return op_mullw;
    case 266: return op_add;
    case 457: return op_divdu;
    case 459: return op_divwu;
    case 489: return op_divd;
    case 491: return op_divw;
    }
    switch (xo) {
    case 0: return op_cmp;
    case 4: return op_tw;
    case 6: return op_lvsl;
    case 7: return op_lvebx;
    case 9: return op_mulhdu;
    case 11: return op_mulhwu;
    case 19: return op_mfcr;
    case 20: return op_lwarx;
    case 21: return op_ldx;
    case 23: return op_lwzx;
    case 24: return op_slw;
    case 26: return op_cntlzw;
    case 27: return op_sld;
    case 28: return op_and;
    case 32: return op_cmpl;
    case 38: return op_lvsr;
    case 39: return op_lvehx;
    case 53: return op_ldux;
    case 55: return op_lwzux;
    case 58: return op_cntlzd;
    case 60: return op_andc;
    case 68: return op_td;
    case 71: return op_lvewx;
    case 73: return op_mulhd;
    case 75: return op_mulhw;
    case 84: return op_ldarx;
    case 87: return op_lbzx;
    case 103: case 359: return op_lvx;
    case 119: return op_lbzux;
    case 124: return op_nor;
    case 135: return op_stvebx;
    case 144: return op_mtcrf;
    case 149: return op_stdx;
    case 150: return op_stwcx;
    case 151: return op_stwx;
    case 167: return op_stvehx;
    case 181: return op_stdux;
    case 183: return op_stwux;
    case 199: return op_stvewx;
    case 214: return op_stdcx;
    case 215: return op_stbx;
    case 231: case 487: return op_stvx;
    case 247: return op_stbux;
    case 279: return op_lhzx;
    case 284: return op_eqv;
    case 311: return op_lhzux;
    case 316: return op_xor;
    case 339: case 371: return op_mfspr;
    case 341: return op_lwax;
    case 343: return op_lhax;
    case 373: return op_lwaux;
    case 375: return op_lhaux;
    case 407: return op_sthx;
    case 412: return op_orc;
    case 439: return op_sthux;
    case 444: return op_or;
    case 467: return op_mtspr;
    case 476: return op_nand;
    case 519: case 775: return op_lvlx;
    case 532: return op_ldbrx;
    case 533: return op_lswx;
    case 534: return op_lwbrx;
    case 535: return op_lfsx;
    case 536: return op_srw;
    case 539: return op_srd;
    case 551: case 807: return op_lvrx;
    case 567: return op_lfsux;
    case 597: return op_lswi;
    case 599: return op_lfdx;
    case 631: return op_lfdux;
    case 647: case 903: return op_stvlx;
    case 660: return op_stdbrx;
    case 661: return op_stswx;
    case 662: return op_stwbrx;
    case 663: return op_stfsx;
    case 679: case 935: return op_stvrx;
    case 695: return op_stfsux;
    case 725: return op_stswi;
    case 727: return op_stfdx;
    case 759: return op_stfdux;
    case 790: return op_lhbrx;
    case 792: return op_sraw;
    case 794: return op_srad;
    case 824: return op_srawi;
    case 826: case 827: return op_sradi;
    case 918: return op_sthbrx;
    case 922: return op_extsh;
    case 954: return op_extsb;
    case 983: return op_stfiwx;
    case 986: return op_extsw;
    case 1014: return op_dcbz;
    // dcbst, dcbf, dcbtst, dcbt, dst, dstst, sync, dss, eieio, icbi
    case 54: case 86: case 246: case 278: case 342: case 374:
    case 598: case 854: return ppu_barrier; // sync, eieio
    case 822: case 982: return op_nop;
    default: return NULL; // includes eciwx, ecowx and the privileged dcbi
    }
}
PpuFn ppu_decode(uint32_t op,int *control) {
    static const PpuFn major[64]={
        [2]=op_tdi,[3]=op_twi,[7]=op_mulli,[8]=op_subfic,[10]=op_cmpli,[11]=op_cmpi,
        [12]=op_addic,[13]=op_addic,[14]=op_addi,[15]=op_addis,[16]=op_bc,[17]=op_sc,[18]=op_b,
        [20]=op_rlwimi,[21]=op_rlwinm,[23]=op_rlwnm,[24]=op_ori,[25]=op_oris,[26]=op_xori,
        [27]=op_xoris,[28]=op_andi,[29]=op_andis,[32]=op_lwz,[33]=op_lwzu,[34]=op_lbz,
        [35]=op_lbzu,[36]=op_stw,[37]=op_stwu,[38]=op_stb,[39]=op_stbu,[40]=op_lhz,[41]=op_lhzu,
        [42]=op_lha,[43]=op_lhau,[44]=op_sth,[45]=op_sthu,[46]=op_lmw,[47]=op_stmw,[48]=op_lfs,
        [49]=op_lfsu,[50]=op_lfd,[51]=op_lfdu,[52]=op_stfs,[53]=op_stfsu,[54]=op_stfd,[55]=op_stfdu};
    unsigned main=op>>26;
    if (control) *control=main>=16 && main<=19;
    switch (main) {
    case 4: return decode_vmx(op);
    case 19:
        switch ((op>>1)&1023) {
        case 16: return op_bclr;
        case 528: return op_bcctr;
        case 0: case 33: case 129: case 150: case 193: case 225: case 257: case 289: case 417: case 449:
            if (control) *control=0;
            break;
        default: return NULL;
        }
        switch ((op>>1)&1023) {
        case 0: return op_mcrf;
        case 33: return op_crnor;
        case 129: return op_crandc;
        case 150: return ppu_barrier; // isync
        case 193: return op_crxor;
        case 225: return op_crnand;
        case 257: return op_crand;
        case 289: return op_creqv;
        case 417: return op_crorc;
        default: return op_cror;
        }
    case 30:
        switch ((op>>1)&15) {
        case 0: case 1: return op_rldicl;
        case 2: case 3: return op_rldicr;
        case 4: case 5: return op_rldic;
        case 6: case 7: return op_rldimi;
        case 8: return op_rldcl;
        case 9: return op_rldcr;
        default: return NULL;
        }
    case 31: return decode31(op);
    case 58: return (op&3)==0?op_ld:(op&3)==1?op_ldu:(op&3)==2?op_lwa:NULL;
    case 62: return (op&3)==0?op_std:(op&3)==1?op_stdu:NULL;
    case 59: case 63: return decode_fpu(op);
    default: return major[main];
    }
}

PpuStatus ppu_d_transfer(Ppu *c,unsigned op,unsigned rt,unsigned ra,uint64_t addr) {
    // Address already computed: use the matching handler with a zero offset.
    if (op<32 || op>45 || rt>=32 || ra>=32) return PPU_UNSUPPORTED;
    static const unsigned char width[]={4,1,4,1,2,2,2};
    unsigned n=width[(op-32)/2],store=(op&4)!=0,update=op&1;
    if (update && (!ra || (!store && ra==rt))) return PPU_UNSUPPORTED;
    PpuStatus rc;
    if (store) rc=wr(c,addr,n,c->gpr[rt]);
    else {
        uint64_t v;
        rc=rd(c,addr,n,&v);
        if (!rc) c->gpr[rt]=(op&~1u)==42?(uint64_t)(int64_t)(int16_t)v:v;
    }
    if (rc && rc!=PPU_REDECODE) return rc;
    if (update) c->gpr[ra]=addr;
    return PPU_OK;
}
PpuStatus ppu_step(Ppu *cpu) {
    uint32_t word;
    PpuStatus rc=ppu_read32(cpu,cpu->pc,&word);
    if (rc) return rc;
    int control;
    PpuFn fn=ppu_decode(word,&control);
    if (!fn) return PPU_UNSUPPORTED;
    rc=fn(cpu,word);
    if (rc && rc!=PPU_REDECODE) return rc;
    if (!control) cpu->pc+=4;
    ++cpu->steps;
    return PPU_OK;
}
PpuStatus ppu_run(Ppu *cpu, uint64_t budget) {
    while (budget--) {
        if (cpu->tick) {
            PpuStatus pending=cpu->tick(cpu);
            if (pending!=PPU_OK) return pending;
        }
        PpuStatus status = ppu_step(cpu);
        if (status != PPU_OK) return status;
    }
    return PPU_BUDGET;
}
const char *ppu_status(PpuStatus status) {
    switch (status) {
    case PPU_OK: return "OK";
    case PPU_STOP: return "STOP";
    case PPU_BAD_ADDRESS: return "BAD_ADDRESS";
    case PPU_UNSUPPORTED: return "UNSUPPORTED";
    case PPU_BUDGET: return "BUDGET";
    case PPU_DEADLOCK: return "DEADLOCK";
    case PPU_TRAP: return "TRAP";
    default: return "UNKNOWN";
    }
}
int ppu_selftest(void) {
    uint8_t mem[256] = {0};
    Ppu cpu;
    ppu_init(&cpu, mem, sizeof(mem), 0);
    // li r3,40; addi r3,r3,2; stw r3,128(0); lwz r4,128(0); blr
    const uint32_t code[] = {0x38600028,0x38630002,0x90600080,0x80800080,0x4e800020};
    for (size_t i = 0; i < sizeof(code)/sizeof(code[0]); ++i)
        if (ppu_write32(&cpu, i * 4, code[i]) != PPU_OK) return 0;
    return ppu_run(&cpu, 16) == PPU_STOP && cpu.gpr[3] == 42 &&
           cpu.gpr[4] == 42 && cpu.steps == 5 && mem[131] == 42;
}
