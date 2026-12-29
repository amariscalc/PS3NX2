// SPDX-License-Identifier: MIT
// Included by guest.c. A single host thread owns all guest memory and devices.
static int pointer(const Ppu *c,uint64_t p,unsigned n,unsigned alignment) {
    return p && !(p&(alignment-1)) && p<=c->size-n;
}
static void put64(Ppu *c,uint32_t addr,uint64_t v) {
    ppu_write32(c,addr,(uint32_t)(v>>32));
    ppu_write32(c,addr+4,(uint32_t)v);
}
static PpuStatus reply(Ppu *c,uint32_t rc) {
    c->gpr[3]=rc;
    return PPU_OK;
}

static PpuStatus thread_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    GuestThread *self=&s->threads[s->current];
    const uint32_t invalid=0x80010002u, missing=0x80010005u;
    switch (g[11]) {
    case 52: { // _sys_ppu_thread_create: param -> {OPD pointer, TLS}
        if (!pointer(c,g[3],8,8) || !pointer(c,g[4],8,4)) return PPU_BAD_ADDRESS;
        if (g[9]>1) return PPU_UNSUPPORTED;
        if (g[7]>3071) return reply(c,invalid);
        if (g[8]>WORK_STACK) return reply(c,0x80010004u);
        uint32_t opd,tls,entry,toc;
        if (ppu_read32(c,g[4],&opd) || ppu_read32(c,g[4]+4,&tls) ||
            !pointer(c,opd,8,4) || ppu_read32(c,opd,&entry) ||
            ppu_read32(c,opd+4,&toc) || !pointer(c,entry,4,4)) return PPU_BAD_ADDRESS;
        unsigned i=1;
        while (i<THREADS && s->threads[i].state!=UNUSED) ++i;
        if (i==THREADS) return reply(c,0x80010001u);
        GuestThread *t=&s->threads[i];
        memset(t,0,sizeof *t);
        t->state=CREATED;
        t->joinable=(unsigned)g[9];
        t->id=0x1000000u+(++s->report->workers);
        t->size=g[8]?((uint32_t)g[8]+4095)&~4095u:4096;
        t->base=RAM+s->extra+HEAP+(i-1)*WORK_STACK;
        memset(c->memory+t->base,0,t->size);
        ppu_init(&t->cpu,c->memory,c->size,entry);
        t->cpu.user=s;
        t->cpu.syscall_fn=c->syscall_fn;
        t->cpu.gpr[1]=t->base+t->size-512;
        t->cpu.gpr[2]=toc;
        t->cpu.gpr[3]=g[5];
        t->cpu.gpr[4]=g[6];
        t->cpu.gpr[13]=tls;
        put64(c,(uint32_t)g[3],t->id);
        return reply(c,0);
    }
    case 41: // _sys_ppu_thread_exit
        self->result=g[3];
        if (self->waiter) {
            GuestThread *parent=&s->threads[self->waiter-1];
            put64(c,parent->output,self->result);
            parent->state=READY;
            self->state=UNUSED;
        } else self->state=self->joinable?FINISHED:UNUSED;
        return PPU_OK;
    case 43:
        s->yielded=1;
        return reply(c,0);
    case 46:
        if (!pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,g[3],self->joinable);
        return reply(c,0);
    case 49:
        if (!pointer(c,g[3],8,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,g[3],self->base);
        ppu_write32(c,g[3]+4,self->size);
        return reply(c,0);
    }
    unsigned i=0;
    while (i<THREADS && (s->threads[i].state==UNUSED || s->threads[i].id!=(uint32_t)g[3])) ++i;
    if (i==THREADS) return reply(c,missing);
    GuestThread *t=&s->threads[i];
    if (g[11]==53) {
        if (t->state!=CREATED) return reply(c,invalid);
        t->state=READY;
        return reply(c,0);
    }
    if (!t->joinable || t->waiter) return reply(c,invalid);
    if (g[11]==45) {
        t->joinable=0;
        if (t->state==FINISHED) t->state=UNUSED;
        return reply(c,0);
    }
    if (self==t) return reply(c,0x80010008u);
    if (!pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
    if (t->state==FINISHED) {
        put64(c,(uint32_t)g[4],t->result);
        t->state=UNUSED;
    } else {
        self->state=WAITING;
        self->output=(uint32_t)g[4];
        t->waiter=s->current+1;
    }
    ++s->report->joins;
    return reply(c,0);
}

#include "sync.inc"

static PpuStatus schedule(Session *s) {
    GuestReport *r=s->report;
    while (r->steps<1000000) {
        GuestThread *t=&s->threads[s->current];
        Ppu *c=&t->cpu;
        r->thread_id=t->id;
#ifdef PS3NX2_RPCS3
        c->io=s->active?io:NULL;
        c->tick=s->active?tick:NULL;
#endif
        s->yielded=0;
        for (unsigned q=0;q<256 && r->steps<1000000;q++) {
            if (c->tick) {
                PpuStatus rc=c->tick(c);
                if (rc!=PPU_OK) return rc;
            }
#if defined(NATIVE_ARM) || defined(TEST_X64)
            if (!c->tick && r->steps<=1000000-16) {
                unsigned n=s->cache.failure ? portable_step(&s->cache,c,256-q)
                                            : native_step(&s->cache,c,256-q);
                if (n) { r->jit_steps+=n; r->steps+=n; q+=n-1; continue; }
            }
#endif
            uint64_t before=c->steps;
            PpuStatus rc=ppu_step(c);
            r->steps+=c->steps-before;
            if (rc!=PPU_OK) return rc;
            if (s->yielded || t->state!=READY) break;
        }
        advance_idle(s);
        unsigned next=s->current;
        int waiting=0;
        do {
            next=(next+1)%THREADS;
            if (s->threads[next].state==READY) break;
            waiting|=s->threads[next].state==WAITING;
        } while (next!=s->current);
        if (s->threads[next].state!=READY) return waiting?PPU_DEADLOCK:PPU_STOP;
        if (r->steps==1000000) return PPU_BUDGET;
        if (next!=s->current) {
            // Conservatively drop reservations before another context can write.
            c->reserved_bytes=0;
            ++r->switches;
        }
        s->current=next;
    }
    return PPU_BUDGET;
}
