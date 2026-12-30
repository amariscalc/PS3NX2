// SPDX-License-Identifier: MIT
// SPU interpreter, channels and memory flow controller.
#include "platform.h"
#include "spu.h"
#include "host_lock.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "spu_tables.inc"

enum { // events
    EV_LR=0x400,EV_S1=0x200,EV_S2=0x100,EV_LE=0x80,EV_ME=0x40,EV_TM=0x20,EV_MB=0x10,EV_QV=0x8,EV_SN=0x2,EV_TG=0x1
};
void spu_touch(Spu *s,uint32_t a,uint32_t n) {
    if (!n) return;
    for (uint32_t g=a>>SPU_GRANULE;g<=(a+n-1)>>SPU_GRANULE && g<SPU_LS>>SPU_GRANULE;g++) if (s->code[g]) { s->code[g]=0; ++s->version[g]; }
}
void spu_ls_read(const Spu *s,uint32_t a,uint8_t *out,uint32_t n) {
    if (!((a|n)&3)) for (uint32_t i=0;i<n;i+=4) { uint32_t v=__builtin_bswap32(s->ls[(a+i)>>2&0xffff]); memcpy(out+i,&v,4); }
    else for (uint32_t i=0;i<n;i++) out[i]=((const uint8_t*)s->ls)[((a+i)&0x3ffff)^3];
}
void spu_ls_write(Spu *s,uint32_t a,const uint8_t *in,uint32_t n) {
    if (!((a|n)&3)) for (uint32_t i=0;i<n;i+=4) { uint32_t v; memcpy(&v,in+i,4); s->ls[(a+i)>>2&0xffff]=__builtin_bswap32(v); }
    else for (uint32_t i=0;i<n;i++) ((uint8_t*)s->ls)[((a+i)&0x3ffff)^3]=in[i];
    spu_touch(s,a,n);
}
static uint64_t now(Spu *s) { return s->hooks && s->hooks->timebase?s->hooks->timebase(s):s->stats->steps/40; }
static uint32_t decrementer(Spu *s) { return s->dec_value-(uint32_t)(now(s)-s->dec_start); }
uint64_t spu_wake_time(Spu *s) {
    if (!s->dec_armed || !(s->event_mask&EV_TM)) return UINT64_MAX;
    return s->dec_start+s->dec_value+1;
}
// A reservation is lost when another agent writes the line, also when it writes the same bytes back.
static void check_reservation(Spu *s) {
    if (!s->reserved) return;
    const uint8_t *p=ppu_at(&s->memory,s->reservation,128);
    if (!p || line_version(s->reservation)!=s->line_version || memcmp(p,s->line,128)) { s->reserved=0; s->event_ack_lr=EV_LR; }
}
uint32_t spu_events(Spu *s) {
    uint32_t e=0;
    if (s->dec_armed && now(s)-s->dec_start>s->dec_value) { s->dec_armed=0; s->event_tm=EV_TM; }
    if (s->event_mask&EV_LR) check_reservation(s);
    e|=s->event_tm|s->event_ack_lr;
    if (s->signal_full[0]) e|=EV_S1;
    if (s->signal_full[1]) e|=EV_S2;
    if (!s->out_full) e|=EV_LE;
    if (!s->intr_full) e|=EV_ME;
    if (s->in_count) e|=EV_MB;
    if (s->queued<MFC_QUEUE) e|=EV_QV;
    if (s->list_stall) e|=EV_SN;
    if (s->tag_ready) e|=EV_TG;
    return e;
}
int spu_mail(Spu *s,uint32_t v) {
    if (s->in_count==4) return 0;
    s->in[s->in_count++]=v;
    return 1;
}
void spu_signal(Spu *s,unsigned which,uint32_t v) {
    which&=1;
    s->signal[which]=s->signal_or>>which&1 && s->signal_full[which]?s->signal[which]|v:v;
    s->signal_full[which]=1;
    ++s->stats->signals;
}

// One contiguous transfer. Data moves in host order words between the local
// store and big-endian main memory, or through the owner for other SPUs.
static SpuStatus transfer(Spu *s,uint64_t ea,uint32_t lsa,uint32_t n,int put) {
    if (!n) return SPU_OK;
    if (n>16384 || (n<16 && ((n&(n-1)) || (ea&(n-1)) || ((ea^lsa)&15))) || (n>=16 && ((ea|lsa|n)&15)) || (lsa&0x3ffff)+n>SPU_LS) return SPU_INVALID;
    lsa&=0x3ffff;
    uint8_t *p=ppu_at(&s->memory,ea,n);
    if (!p) {
        int done=s->hooks && s->hooks->remote?s->hooks->remote(s,ea,n,lsa,put):0;
        if (done<0) return SPU_STALL; // the other SPU is busy: the command stays queued
        uint32_t first=65536-((uint32_t)ea&65535);
        if (!done && first<n && ppu_at(&s->memory,ea,1)) { // two regions that are neighbours only for the guest
            SpuStatus rc=transfer(s,ea,lsa,first,put);
            return rc?rc:transfer(s,ea+first,lsa+first,n-first,put);
        }
        if (!done) return SPU_INVALID;
    }
    if (put) s->stats->put_bytes+=n; else s->stats->get_bytes+=n;
    if (!p) return SPU_OK;
    if (put) { if (s->shared) __atomic_thread_fence(__ATOMIC_RELEASE); spu_ls_read(s,lsa,p,n); ppu_dirty(&s->memory,ea,n); }
    else { spu_ls_write(s,lsa,p,n); if (s->shared) __atomic_thread_fence(__ATOMIC_ACQUIRE); }
    return SPU_OK;
}
static SpuStatus execute(Spu *s,MfcCommand *c) {
    if (s->shared && c->cmd&3) __atomic_thread_fence(__ATOMIC_SEQ_CST); // fence and barrier forms
    unsigned op=c->cmd&~0x1bu; // drop fence, barrier, start and result hints
    if ((c->cmd&0xe0)==0xa0) { // sndsig: a one word put to a signal register
        if (c->size!=4) return SPU_INVALID;
        SpuStatus rc=transfer(s,c->ea,c->lsa,4,1);
        if (!rc) ++s->stats->signals;
        return rc;
    }
    if (c->cmd==0xc0 || c->cmd==0xc8 || c->cmd==0xcc) return SPU_OK;
    if (c->cmd==0x80 || c->cmd==0x81 || c->cmd==0x8d || c->cmd==0x8f) return SPU_OK; // cache hints
    if (c->cmd==0x89) { // sdcrz
        uint8_t *p=ppu_at(&s->memory,c->ea&~UINT64_C(127),c->size);
        if (!p) return SPU_INVALID;
        memset(p,0,c->size);
        ppu_dirty(&s->memory,c->ea&~UINT64_C(127),c->size);
        return SPU_OK;
    }
    if (op!=0x20 && op!=0x24 && op!=0x40 && op!=0x44) return SPU_UNKNOWN;
    int put=!(op&0x40);
    if (!(op&4)) return transfer(s,c->ea,c->lsa,c->size,put);
    // List: eal holds the local address of {stall, size, eal} pairs.
    ++s->stats->dma_lists;
    if (c->size&7 || c->size>16384) return SPU_INVALID;
    while (c->size) {
        uint32_t at=(uint32_t)c->ea&0x3fff8,size=s->ls[at>>2],eal=s->ls[(at>>2)+1],n=size&0x7fff;
        // Elements keep the low four bits of the effective address.
        SpuStatus rc=transfer(s,(c->ea&~UINT64_C(0xffffffff))|eal,(c->lsa&0x3fff0)|(eal&15),n,put);
        if (rc) return rc;
        c->ea=(c->ea&~UINT64_C(0xffffffff))|(at+8);
        c->size-=8;
        c->lsa+=(n+15)&~15u;
        if (size>>31) { s->list_stall|=1u<<c->tag; return SPU_STALL; }
    }
    return SPU_OK;
}
// Commands run in issue order, so fences and barriers hold by construction. A
// stalled list keeps its tag busy and later commands of other tags continue.
static SpuStatus drain(Spu *s) {
    unsigned kept=0;
    SpuStatus result=SPU_OK;
    uint32_t blocked=0;
    for (unsigned i=0;i<s->queued;i++) {
        MfcCommand c=s->queue[i];
        uint32_t bit=1u<<c.tag;
        if (result || (blocked|s->list_stall)&bit) { blocked|=bit; s->queue[kept++]=c; continue; }
        SpuStatus rc=execute(s,&c);
        if (rc==SPU_STALL) { blocked|=bit; if (c.size) s->queue[kept++]=c; else s->queue[kept++]=(MfcCommand){0xc0,0,0,c.tag,0}; }
        else if (rc) result=rc;
    }
    s->queued=kept;
    return result;
}
void spu_drain(Spu *s) { drain(s); }
SpuStatus spu_proxy(Spu *s,const MfcCommand *c) { MfcCommand k=*c; ++s->stats->dma_commands; return execute(s,&k); }
static uint32_t pending_tags(const Spu *s) { uint32_t m=0; for (unsigned i=0;i<s->queued;i++) m|=1u<<s->queue[i].tag; return m; }
static uint32_t complete_tags(const Spu *s) { return s->tag_mask&~pending_tags(s); }
static int tag_status(Spu *s) { // evaluates a pending update request
    if (s->tag_ready || !s->tag_update) return s->tag_ready!=0;
    uint32_t done=complete_tags(s);
    if (s->tag_update==1 || (s->tag_update==2 && done) || (s->tag_update==3 && done==s->tag_mask)) { s->tag_ready=1; s->tag_update=0; }
    return s->tag_ready!=0;
}
static SpuStatus command(Spu *s,uint32_t cmd) {
    cmd&=0xff;
    ++s->stats->dma_commands;
    uint64_t ea=(uint64_t)s->eah<<32|s->eal;
    if (cmd==0xd0 || cmd==0xb4 || cmd==0xb0 || cmd==0xb8) { // atomic line commands
        uint64_t line=ea&~UINT64_C(127);
        uint32_t lsa=s->lsa&0x3ff80;
        uint8_t *p=ppu_at(&s->memory,line,128);
        if (!p) return SPU_INVALID;
        ++s->stats->atomics;
        if (cmd==0xd0 || (cmd==0xb4 && s->reservation==line)) check_reservation(s); // what this command replaces may already be lost
        uint32_t *lock=line_lock((uint32_t)line);
        uint64_t *word=(uint64_t*)(void*)p;
        if (cmd==0xd0) {
            uint64_t copy[16];
            for (unsigned i=0;i<16;i++) copy[i]=__atomic_load_n(word+i,__ATOMIC_ACQUIRE);
            s->line_version=line_version((uint32_t)line);
            line_unlock(lock);
            memcpy(s->line,copy,128);
            s->reservation=line;
            s->reserved=1;
            spu_ls_write(s,lsa,s->line,128);
            s->atomic=4;
            s->atomic_full=1;
            return SPU_OK;
        }
        int ok=1;
        uint64_t next[16];
        uint8_t bytes[128];
        spu_ls_read(s,lsa,bytes,128);
        memcpy(next,bytes,128);
        if (cmd==0xb4) {
            // The line is compared by value, which also detects PPU and DMA stores. Only
            // words that change are written, each with a compare and swap, so a plain
            // store to another word of the line by a different thread is never undone.
            uint64_t old[16];
            memcpy(old,s->line,128);
            ok=s->reserved && s->reservation==line;
            if (ok && line_version((uint32_t)line)!=s->line_version) { ok=0; s->event_ack_lr=EV_LR; }
            for (unsigned i=0;i<16 && ok;i++) ok=__atomic_load_n(word+i,__ATOMIC_ACQUIRE)==old[i];
            unsigned done=0;
            for (;done<16 && ok;done++) if (next[done]!=old[done]) {
                uint64_t seen=old[done];
                ok=__atomic_compare_exchange_n(word+done,&seen,next[done],0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);
                if (!ok) break;
            }
            if (!ok) for (unsigned i=0;i<done;i++) if (next[i]!=old[i]) { uint64_t seen=next[i]; __atomic_compare_exchange_n(word+i,&seen,old[i],0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED); }
            s->reserved=0;
            s->atomic=!ok;
            s->atomic_full=1;
            if (!ok) ++s->stats->atomic_failures;
        } else {
            for (unsigned i=0;i<16;i++) __atomic_store_n(word+i,next[i],__ATOMIC_RELEASE);
            if (s->reserved && s->reservation==line) s->reserved=0;
            if (cmd==0xb0) { s->atomic=2; s->atomic_full=1; }
        }
        if (ok) line_updated(lock);
        line_unlock(lock);
        if (ok) { ppu_dirty(&s->memory,line,128); s->stats->put_bytes+=128; }
        return SPU_OK;
    }
    if (s->tag>31) return SPU_INVALID;
    if (s->queued==MFC_QUEUE) return SPU_STALL;
    s->queue[s->queued++]=(MfcCommand){cmd,s->lsa&0x3ffff,s->size,s->tag,ea};
    if (s->queued>s->stats->max_queue) s->stats->max_queue=s->queued;
    return SPU_OK;
}
static uint32_t channel_count(Spu *s,unsigned ch) {
    switch (ch) {
    case 0: return (spu_events(s)&s->event_mask)!=0;
    case 3: case 4: return s->signal_full[ch-3];
    case 21: return MFC_QUEUE-s->queued;
    case 24: if (!tag_status(s)) { drain(s); tag_status(s); } return s->tag_ready;
    case 25: return s->list_stall!=0;
    case 27: return s->atomic_full;
    case 28: return !s->out_full;
    case 29: return s->in_count;
    case 30: return !s->intr_full;
    case 1: case 2: case 7: case 8: case 9: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 19: case 20: case 22: case 23: case 26: return 1;
    default: return 0;
    }
}
static SpuStatus read_channel(Spu *s,unsigned ch,uint32_t *v) {
    switch (ch) {
    case 0: {
        uint32_t e=spu_events(s)&s->event_mask;
        if (!e) return SPU_STALL;
        *v=e; return SPU_OK;
    }
    case 3: case 4:
        if (!s->signal_full[ch-3]) return SPU_STALL;
        *v=s->signal[ch-3]; s->signal[ch-3]=0; s->signal_full[ch-3]=0; return SPU_OK;
    case 8: *v=decrementer(s); return SPU_OK;
    case 11: *v=s->event_mask; return SPU_OK;
    case 12: *v=s->tag_mask; return SPU_OK;
    case 13: *v=s->interrupts; return SPU_OK;
    case 15: *v=s->srr0; return SPU_OK;
    case 24: {
        // Waiting for a tag is what makes outstanding transfers visible.
        if (!tag_status(s)) {
            SpuStatus rc=drain(s);
            if (rc) return rc;
            if (!tag_status(s)) return SPU_STALL;
        }
        *v=complete_tags(s);
        s->tag_ready=0;
        return SPU_OK;
    }
    case 25: if (!s->list_stall) return SPU_STALL; *v=s->list_stall; return SPU_OK;
    case 27: if (!s->atomic_full) return SPU_STALL; *v=s->atomic; s->atomic_full=0; return SPU_OK;
    case 29:
        if (!s->in_count) return SPU_STALL;
        *v=s->in[0]; --s->in_count;
        memmove(s->in,s->in+1,s->in_count*sizeof *s->in);
        ++s->stats->received; return SPU_OK;
    default: return SPU_UNKNOWN;
    }
}
static SpuStatus write_channel(Spu *s,unsigned ch,uint32_t v) {
    switch (ch) {
    case 1: s->event_mask=v; return SPU_OK;
    case 2: if (v&EV_LR) s->event_ack_lr=0; if (v&EV_TM) s->event_tm=0; return SPU_OK;
    case 7: s->dec_value=v; s->dec_start=now(s); s->dec_armed=1; return SPU_OK;
    case 9: return SPU_OK;
    case 14: s->srr0=v&SPU_MASK; return SPU_OK;
    case 16: s->lsa=v; return SPU_OK;
    case 17: s->eah=v; return SPU_OK;
    case 18: s->eal=v; return SPU_OK;
    case 19: s->size=v&0x7fff; return SPU_OK;
    case 20: s->tag=v; return SPU_OK;
    case 21: return command(s,v);
    case 22: s->tag_mask=v; return SPU_OK;
    case 23: if (v>2) return SPU_INVALID; s->tag_update=v+1; s->tag_ready=0; return SPU_OK;
    case 26: s->list_stall&=~(1u<<(v&31)); return SPU_OK;
    case 28: if (s->out_full) return SPU_STALL; s->out=v; s->out_full=1; ++s->stats->sent; return SPU_OK;
    case 30:
        if (s->hooks && s->hooks->interrupt) return s->hooks->interrupt(s,v);
        if (s->intr_full) return SPU_STALL;
        s->intr=v; s->intr_full=1; return SPU_OK;
    default: return SPU_UNKNOWN;
    }
}
#include "spu_ops.inc"
SOP(rdch) {
    uint32_t v=0;
    SpuStatus rc=read_channel(s,RA,&v);
    if (rc) return rc;
    s->r[RT][0]=v; s->r[RT][1]=s->r[RT][2]=s->r[RT][3]=0;
    return branch(s,0,0);
}
SOP(rchcnt) { uint32_t v=channel_count(s,RA); s->r[RT][0]=v; s->r[RT][1]=s->r[RT][2]=s->r[RT][3]=0; return branch(s,0,0); }
SOP(wrch) { SpuStatus rc=write_channel(s,RA,s->r[RT][0]); return rc?rc:branch(s,0,0); }
SOP(mfcparam) { return write_channel(s,RA,s->r[RT][0]); }
SOP(stop) {
    uint32_t code=op>>21==0x140?0x3fff:op&0x3fff;
    if (s->hooks && s->hooks->stop) {
        uint32_t at=s->pc;
        SpuStatus rc=s->hooks->stop(s,code);
        if (rc) return rc;
        return s->pc==at?branch(s,0,0):SPU_OK; // the owner may have redirected execution
    }
    s->stop=code<<16|2;
    s->state=SPU_STOPPED;
    return branch(s,0,0);
}
SOP(sync) { (void)op; for (unsigned g=0;g<SPU_LS>>SPU_GRANULE;g++) if (s->code[g]) { s->code[g]=0; ++s->version[g]; } return branch(s,0,0); }

typedef struct { uint8_t magnitude,control; uint16_t value; SpuFn fn; } SpuEntry;
static const SpuEntry entries[]={
#define E(m,v,f) {m,0,v,s_##f},
#define C(m,v,f) {m,1,v,s_##f},
    C(0,0x0,stop) E(0,0x1,nop) C(0,0x2,sync) E(0,0x3,nop) E(0,0xc,mfspr) C(0,0xd,rdch) C(0,0xf,rchcnt)
    E(0,0x40,sf) E(0,0x41,or) E(0,0x42,bg) E(0,0x48,sfh) E(0,0x49,nor) E(0,0x53,absdb)
    E(0,0x58,rot) E(0,0x59,rotm) E(0,0x5a,rotma) E(0,0x5b,shl) E(0,0x5c,roth) E(0,0x5d,rothm) E(0,0x5e,rotmah) E(0,0x5f,shlh)
    E(0,0x78,roti) E(0,0x79,rotmi) E(0,0x7a,rotmai) E(0,0x7b,shli) E(0,0x7c,rothi) E(0,0x7d,rothmi) E(0,0x7e,rotmahi) E(0,0x7f,shlhi)
    E(0,0xc0,a) E(0,0xc1,and) E(0,0xc2,cg) E(0,0xc8,ah) E(0,0xc9,nand) E(0,0xd3,avgb) E(0,0x10c,nop) C(0,0x10d,wrch)
    C(0,0x128,biz) C(0,0x129,binz) C(0,0x12a,bihz) C(0,0x12b,bihnz) C(0,0x140,stop) E(0,0x144,stqx)
    C(0,0x1a8,bi) C(0,0x1a9,bisl) C(0,0x1aa,iret) C(0,0x1ab,bisled) E(0,0x1ac,nop)
    E(0,0x1b0,gb) E(0,0x1b1,gbh) E(0,0x1b2,gbb) E(0,0x1b4,fsm) E(0,0x1b5,fsmh) E(0,0x1b6,fsmb) E(0,0x1b8,frest) E(0,0x1b9,frsqest)
    E(0,0x1c4,lqx) E(0,0x1cc,rotqbybi) E(0,0x1cd,rotqmbybi) E(0,0x1cf,shlqbybi) E(0,0x1d4,cbx) E(0,0x1d5,chx) E(0,0x1d6,cwx) E(0,0x1d7,cdx)
    E(0,0x1d8,rotqbi) E(0,0x1d9,rotqmbi) E(0,0x1db,shlqbi) E(0,0x1dc,rotqby) E(0,0x1dd,rotqmby) E(0,0x1df,shlqby) E(0,0x1f0,orx)
    E(0,0x1f4,cbd) E(0,0x1f5,chd) E(0,0x1f6,cwd) E(0,0x1f7,cdd) E(0,0x1f8,rotqbii) E(0,0x1f9,rotqmbii) E(0,0x1fb,shlqbii)
    E(0,0x1fc,rotqbyi) E(0,0x1fd,rotqmbyi) E(0,0x1ff,shlqbyi) E(0,0x201,nop) E(0,0x240,cgt) E(0,0x241,xor) E(0,0x248,cgth) E(0,0x249,eqv)
    E(0,0x250,cgtb) E(0,0x253,sumb) C(0,0x258,hgt) E(0,0x2a5,clz) E(0,0x2a6,xswd) E(0,0x2ae,xshw) E(0,0x2b4,cntb) E(0,0x2b6,xsbh)
    E(0,0x2c0,clgt) E(0,0x2c1,andc) E(0,0x2c2,fcgt) E(0,0x2c4,fa) E(0,0x2c5,fs) E(0,0x2c6,fm) E(0,0x2c8,clgth) E(0,0x2c9,orc) E(0,0x2ca,fcmgt)
    E(0,0x2cc,dfa) E(0,0x2cd,dfs) E(0,0x2ce,dfm) E(0,0x2d0,clgtb) C(0,0x2d8,hlgt) E(0,0x35c,dfma) E(0,0x35d,dfms) E(0,0x35e,dfnms) E(0,0x35f,dfnma)
    E(0,0x3c0,ceq) E(0,0x3ce,mpyhhu) E(0,0x340,addx) E(0,0x341,sfx) E(0,0x342,cgx) E(0,0x343,bgx) E(0,0x346,mpyhha) E(0,0x34e,mpyhhau)
    E(0,0x398,fscrrd) E(0,0x3b8,fesd) E(0,0x3b9,frds) E(0,0x3ba,fscrwr) E(0,0x3c2,fceq) E(0,0x3c4,mpy) E(0,0x3c5,mpyh) E(0,0x3c6,mpyhh)
    E(0,0x3c7,mpys) E(0,0x3c8,ceqh) E(0,0x3ca,fcmeq) E(0,0x3cc,mpyu) E(0,0x3d0,ceqb) E(0,0x3d4,fi) C(0,0x3d8,heq)
    E(1,0x1d8,cflts) E(1,0x1d9,cfltu) E(1,0x1da,csflt) E(1,0x1db,cuflt)
    C(2,0x40,brz) E(2,0x41,stqa) C(2,0x42,brnz) C(2,0x44,brhz) C(2,0x46,brhnz) E(2,0x47,stqr) C(2,0x60,bra) E(2,0x61,lqa) C(2,0x62,brasl)
    C(2,0x64,br) E(2,0x65,fsmbi) C(2,0x66,brsl) E(2,0x67,lqr) E(2,0x81,il) E(2,0x82,ilhu) E(2,0x83,ilh) E(2,0xc1,iohl)
    E(3,0x4,ori) E(3,0x5,orhi) E(3,0x6,orbi) E(3,0xc,sfi) E(3,0xd,sfhi) E(3,0x14,andi) E(3,0x15,andhi) E(3,0x16,andbi) E(3,0x1c,ai) E(3,0x1d,ahi)
    E(3,0x24,stqd) E(3,0x34,lqd) E(3,0x44,xori) E(3,0x45,xorhi) E(3,0x46,xorbi) E(3,0x4c,cgti) E(3,0x4d,cgthi) E(3,0x4e,cgtbi) C(3,0x4f,hgti)
    E(3,0x5c,clgti) E(3,0x5d,clgthi) E(3,0x5e,clgtbi) C(3,0x5f,hlgti) E(3,0x74,mpyi) E(3,0x75,mpyui) E(3,0x7c,ceqi) E(3,0x7d,ceqhi) E(3,0x7e,ceqbi) C(3,0x7f,heqi)
    E(4,0x8,nop) E(4,0x9,nop) E(4,0x21,ila) E(7,0x8,selb) E(7,0xb,shufb) E(7,0xc,mpya) E(7,0xd,fnms) E(7,0xe,fma) E(7,0xf,fms)
#undef E
#undef C
};
static SpuFn table[2048];
static uint8_t controls[2048];
void spu_prepare(void) {
    for (unsigned i=0;i<sizeof entries/sizeof *entries;i++) {
        const SpuEntry *e=entries+i;
        for (unsigned k=0;k<1u<<e->magnitude;k++) { table[(unsigned)e->value<<e->magnitude|k]=e->fn; controls[(unsigned)e->value<<e->magnitude|k]=e->control; }
    }
}
SpuFn spu_decode(uint32_t word,int *control) {
    if (!table[1]) spu_prepare();
    int ends=controls[word>>21];
    SpuFn fn=table[word>>21];
    if (word>>21==0x10d) { // MFC parameter channels never wait
        unsigned ch=(word>>7)&127;
        if ((ch>=16 && ch<=20) || ch==22) { fn=s_mfcparam; ends=0; }
    }
    if (control) *control=ends;
    return fn;
}
// Interrupts are taken between instructions when enabled and an event is pending.
void spu_deliver(Spu *s) {
    if (s->interrupts && spu_events(s)&s->event_mask) { s->interrupts=0; s->srr0=s->pc; s->pc=0; }
}
SpuStatus spu_single(Spu *s) {
    uint32_t word=s->ls[s->pc>>2];
    s->stats->pc=s->pc;
    s->stats->opcode=word;
    int control;
    SpuFn fn=spu_decode(word,&control);
    if (!fn) return SPU_UNKNOWN;
    SpuStatus rc=fn(s,word);
    if (rc==SPU_REDECODE) rc=SPU_OK;
    if (rc) return rc;
    if (!control) s->pc=(s->pc+4)&SPU_MASK;
    ++s->stats->steps;
    return SPU_OK;
}
SpuStatus spu_step(Spu *s) {
    spu_decode(0,NULL);
    uint64_t old=platform_float_enter(1,0);
    SpuStatus rc=spu_single(s);
    platform_float_leave(old);
    return rc;
}
SpuStatus spu_run(Spu *s,unsigned budget) {
    if (s->state!=SPU_RUNNING) return SPU_OK;
    spu_decode(0,NULL);
    SpuStatus rc=SPU_OK;
    if (s->interrupts) spu_deliver(s);
    s->stalled=0;
    if (s->cache) rc=spu_cache_run(s->cache,s,budget);
    else {
        uint64_t old=platform_float_enter(1,0);
        while (budget-- && s->state==SPU_RUNNING && !(rc=spu_single(s)))
            if (s->stats->limit!=UINT64_MAX && s->stats->steps>=(s->stats->limit?s->stats->limit:1000000)) { rc=SPU_LIMIT; break; }
        platform_float_leave(old);
    }
    if (rc==SPU_STALL) { s->stalled=1; ++s->stats->stalls; rc=SPU_OK; }
    // Queued transfers finish by the end of the slice, also after the program stopped.
    if (!rc) rc=drain(s);
    return rc==SPU_HALTED?SPU_OK:rc;
}
Spu *spu_create(uint8_t *ram,size_t size,GuestMap *map,SpuStats *stats) {
    Spu *s=aligned_alloc(16,(sizeof *s+15)&~(size_t)15);
    if (!s) return NULL;
    memset(s,0,sizeof *s);
    s->ls=aligned_alloc(16,SPU_LS);
    if (!s->ls) { free(s); return NULL; }
    memset(s->ls,0,SPU_LS);
    ppu_init(&s->memory,ram,size,0);
    s->memory.map=map;
    s->stats=stats;
    return s;
}
void spu_destroy(Spu *s) { if (s) { free(s->ls); free(s); } }
int spu_selftest(void) {
    SpuStats stats={0};
    Spu *s=spu_create(NULL,0,NULL,&stats);
    if (!s) return 0;
    // ila r1,0x1000; ila r2,20; ai r3,r2,2; a r4,r2,r3; stqd r4,-16(r1); lqd r5,-16(r1); stop 2
    static const uint32_t code[]={0x42080001,0x42000a02,0x1c008103,0x18008184,0x24ffc084,0x34ffc085,2};
    memcpy(s->ls,code,sizeof code);
    s->state=SPU_RUNNING;
    int ok=spu_run(s,100)==SPU_OK && s->state==SPU_STOPPED && stats.steps==7;
    for (unsigned i=0;i<4;i++) ok=ok && s->r[5][i]==42 && s->ls[0xff0/4+i]==42;
    spu_destroy(s);
    return ok;
}
