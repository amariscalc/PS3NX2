// SPDX-License-Identifier: MIT
// Included by guest.c. A single host thread owns all guest memory and devices.
static int pointer(const Ppu *c,uint64_t p,uint64_t n,unsigned alignment) {
    return p && !(p&(alignment-1)) && n<UINT32_MAX && ppu_at(c,p,(size_t)n);
}
static void put64(Ppu *c,uint32_t addr,uint64_t v) {
    ppu_write32(c,addr,(uint32_t)(v>>32));
    ppu_write32(c,addr+4,(uint32_t)v);
}
static uint32_t get32(const Ppu *c,uint64_t a) { uint32_t v=0; ppu_read32(c,a,&v); return v; }
static PpuStatus reply(Ppu *c,uint32_t rc) {
    c->gpr[3]=rc;
    return PPU_OK;
}

// Virtual time is one microsecond per instruction plus skipped idle time.
// Titles started from a disc use the host clock instead.
static uint64_t guest_now(Session *s) {
    if (s->clock) return s->clock(s->io->user);
    uint64_t running=s->slice?s->threads[s->current].cpu.steps-s->slice_base:0;
    return s->skipped_us+s->report->steps+running;
}
static uint64_t guest_timebase(Ppu *c) {
    uint64_t now=guest_now(c->user);
    return now/10*798+now%10*798/10;
}
static int heap_free(Session *s,uint32_t base);
static void release_stack(Session *s,GuestThread *t) {
    if (t->region) { quiesce(s); if (guest_map_remove(s->map,t->region)) t->region=0; resume(s); }
    if (t->tls) { heap_free(s,t->tls); t->tls=0; }
}
static uint32_t map_stack(Session *s,GuestThread *t,uint32_t size) {
    uint32_t bytes=(size+65535)&~65535u;
    t->region=guest_map_reserve(s->map,0xd0000000u,0xe0000000u,bytes,65536);
    if (!t->region || !guest_map_add(s->map,t->region,bytes)) { t->region=0; return 0; }
    // The stack ends at the top of the region, as on LV2.
    return t->region+bytes-size;
}

// Shared by the LV2 call and the runtime library.
static uint32_t create_thread(Ppu *c,Session *s,uint32_t opd,uint32_t tls,uint64_t arg,uint64_t unknown,
                              int priority,uint64_t stack,uint64_t flags,GuestThread **made) {
    uint32_t entry=get32(c,opd),toc=get32(c,(uint64_t)opd+4);
    if (priority<-512 || priority>3071) return E_INVAL;
    if (stack>16*1024*1024) return E_NOMEM;
    unsigned i=1;
    while (i<THREADS && (s->threads[i].state!=UNUSED || s->threads[i].lane)) ++i; // a lane may still be leaving it
    if (i==THREADS) return E_AGAIN;
    GuestThread *t=&s->threads[i];
    memset(t,0,sizeof *t);
    t->size=stack?((uint32_t)stack+4095)&~4095u:4096;
    t->base=map_stack(s,t,t->size);
    if (!t->base) return E_NOMEM;
    t->state=CREATED;
    t->joinable=(unsigned)flags&1;
    t->priority=priority;
    t->id=0x1000000u+(++s->report->workers);
    ppu_init(&t->cpu,NULL,0,entry);
    t->cpu.map=s->map;
    t->cpu.user=s;
    t->cpu.syscall_fn=lv2;
    t->cpu.timebase=guest_timebase;
    t->cpu.gpr[1]=t->base+t->size-512;
    t->cpu.gpr[2]=toc;
    t->cpu.gpr[3]=arg;
    t->cpu.gpr[4]=unknown;
    t->cpu.gpr[13]=tls;
    // Falling off the entry function ends the thread with its return value.
    t->cpu.lr=s->exit_veneer;
    *made=t;
    return 0;
}
static PpuStatus exit_thread(Session *s,GuestThread *self,uint64_t value) {
    self->result=value;
    release_stack(s,self);
    if (self->waiter) {
        GuestThread *parent=&s->threads[self->waiter-1];
        if (parent->output) put64(&parent->cpu,parent->output,value);
        parent->state=READY;
        self->state=UNUSED;
    } else self->state=self->joinable?FINISHED:UNUSED;
    return PPU_OK;
}
static PpuStatus thread_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    GuestThread *self=&s->threads[s->current];
    switch (g[11]) {
    case 52: { // _sys_ppu_thread_create: param -> {OPD pointer, TLS}
        if (!pointer(c,g[3],8,8) || !pointer(c,g[4],8,4)) return PPU_BAD_ADDRESS;
        if (g[9]>1) return PPU_UNSUPPORTED;
        uint32_t opd=get32(c,g[4]),tls=get32(c,g[4]+4);
        if (!pointer(c,opd,8,4) || !pointer(c,get32(c,opd),4,4)) return PPU_BAD_ADDRESS;
        GuestThread *t;
        uint32_t rc=create_thread(c,s,opd,tls,g[5],g[6],(int32_t)g[7],g[8],g[9],&t);
        if (!rc) put64(c,(uint32_t)g[3],t->id);
        return reply(c,rc);
    }
    case 41: return exit_thread(s,self,g[3]);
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
    if (i==THREADS) return reply(c,E_SRCH);
    GuestThread *t=&s->threads[i];
    switch (g[11]) {
    case 47:
        if ((int32_t)g[4]<-512 || (int32_t)g[4]>3071) return reply(c,E_INVAL);
        t->priority=(int32_t)g[4];
        return reply(c,0);
    case 48:
        if (!pointer(c,g[4],4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,g[4],(uint32_t)t->priority);
        return reply(c,0);
    case 56: return reply(c,0); // the name is only visible to a debugger
    case 53:
        if (t->state!=CREATED) return reply(c,E_INVAL);
        t->state=READY;
        return reply(c,0);
    }
    if (!t->joinable || t->waiter) return reply(c,E_INVAL);
    if (g[11]==45) {
        t->joinable=0;
        if (t->state==FINISHED) t->state=UNUSED;
        return reply(c,0);
    }
    if (self==t) return reply(c,E_DEADLK);
    if (g[4] && !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
    if (t->state==FINISHED) {
        if (g[4]) put64(c,(uint32_t)g[4],t->result);
        t->state=UNUSED;
    } else {
        self->state=WAITING;
        self->output=(uint32_t)g[4];
        t->waiter=s->current+1;
    }
    ++s->report->joins;
    return reply(c,0);
}

// Run a guest function on the calling thread. finish_callback() resumes the
// caller once the function returns through the shared return veneer.
static PpuStatus guest_call(Ppu *c,Session *s,uint32_t opd,unsigned kind,uint32_t arg,uint32_t extra) {
    GuestThread *t=&s->threads[s->current];
    if (!pointer(c,opd,8,4) || !pointer(c,get32(c,opd),4,4)) return PPU_BAD_ADDRESS;
    if (t->depth==CALLBACKS) return PPU_UNSUPPORTED;
    t->frames[t->depth++]=(Callback){c->lr,c->gpr[1],c->gpr[2],kind,arg,extra};
    // A minimal frame protects the caller's link area.
    c->gpr[1]-=128;
    put64(c,(uint32_t)c->gpr[1],c->gpr[1]+128);
    c->lr=s->return_veneer;
    c->gpr[2]=get32(c,(uint64_t)opd+4);
    c->pc=get32(c,opd);
    return PPU_OK;
}

#include "sync.inc"

static PpuStatus schedule(Session *s) {
    GuestReport *r=s->report;
    const unsigned quantum=s->unbounded?4096:256;
    uint64_t polled=0,spins=0,looked_at=0,mark=0;
    unsigned waits=0;
    unsigned idle=0,turns=0;
    uint64_t seen=0,since=s->io && s->io->watchdog_us?guest_now(s):0,looked=0;
    while (r->steps<s->budget) {
        GuestThread *t=&s->threads[s->current];
        Ppu *c=&t->cpu;
        r->thread_id=t->id;
        c->io=s->active?io:NULL;
        kernel_breathe(s);
        if (s->lanes && s->lanes->failure) { s->current=s->lanes->failed; return s->lanes->failure; }
        s->yielded=0; s->keeper=s->current;
        if (t->state==READY && !t->lane) for (uint64_t q=0;q<quantum && r->steps<s->budget;) {
            uint64_t left=quantum-q;
            if (left>s->budget-r->steps) left=s->budget-r->steps;
            int live=spu_live(s);
            if (live && left>128) left=128;
            uint64_t before=c->steps;
            s->slice=1;
            s->slice_base=before;
            kernel_leave(s,1);
            PpuStatus rc=ppu_cache_run(s->cache,c,left);
            kernel_enter(s); s->current=s->keeper;
            uint64_t ran=c->steps-before;
            s->slice=0;
            r->steps+=ran;
            q+=ran;
            if (rc!=PPU_OK) return rc;
            // An SPU issues about two instructions while the PPU completes one.
            int moved;
            if (live && (rc=spu_slice(s,ran<32?64:2*(unsigned)ran,&moved))!=PPU_OK) return rc;
            c->io=s->active?io:NULL;
            if (s->yielded || t->state!=READY) break;
        }
        if (s->io && s->io->poll && r->steps-polled>=2000000) {
            polled=r->steps;
            if (!s->io->poll(s->io->user)) { r->cancelled=1; return PPU_STOP; }
        }
        // Activity: service calls, frames, SPU transfers and RSX packets. A guest that only computes for this long is taken for hung.
        if (since && ++looked%512==0) {
            uint64_t now=guest_now(s),mark=r->calls+r->frames+(uint64_t)r->spu.dma_commands+r->spu.sent+r->spu.received+engine_methods(s);
            if (mark!=seen) { seen=mark; since=now?now:1; }
            else if (now-since>s->io->watchdog_us) { r->hung=1; return PPU_BUDGET; }
        }
        if (s->crew || s->engine) __atomic_store_n(&s->shared_time,guest_now(s),__ATOMIC_RELAXED);
        if (s->engine) {
            PpuStatus rc=engine_poll(s);
            if (rc!=PPU_OK) return rc;
        }
        // Nothing else polls the applet and the controllers while the RSX presents by itself, or while every thread sleeps.
        if (s->clock && s->io->poll) {
            uint64_t t0=platform_microseconds();
            if (t0-looked_at>8000) { looked_at=t0; if (!s->io->poll(s->io->user)) { r->cancelled=1; return PPU_STOP; } }
        }
        if (rsx_pending(s)) { PpuStatus rc=rsx_advance(s,4096,NULL); if (rc!=PPU_OK) return rc; }
        s->rsx_blocked=0; // a semaphore may have been released meanwhile
        advance_idle(s);
        rsx_events(s);
        // Threads take turns. One that is more urgent than every other ready thread gets several in a row, which is
        // what a second hardware thread and strict priorities give it on the console, without starving the rest.
        if (t->state==READY && !s->yielded && turns<15) {
            int first=0;
            for (unsigned i=0;i<THREADS;i++) if (i!=s->current && s->threads[i].state==READY && !s->threads[i].lane) { if (s->threads[i].priority<=t->priority) { first=0; break; } first=1; }
            if (first) { ++turns; continue; }
        }
        turns=0;
        unsigned next=s->current;
        int waiting=0;
        do {
            next=(next+1)%THREADS;
            if (s->threads[next].state==READY && !s->threads[next].lane) break;
            waiting|=s->threads[next].state==WAITING;
        } while (next!=s->current);
        if (s->threads[next].state!=READY || s->threads[next].lane) {
            if (lanes_busy(s)) { // another host thread is running guest code
                if (spu_live(s)) { int moved; PpuStatus rc=spu_slice(s,1024,&moved); if (rc!=PPU_OK) return rc; }
                if (s->io->poll && ++spins%256==0 && !s->io->poll(s->io->user)) { r->cancelled=1; return PPU_STOP; }
                kernel_sleep(s,20,0); idle=waits=0; continue;
            }
            if (!waiting) return PPU_STOP;
            if (media_active(s)) { waits=0; if (s->io->poll && ++spins%256==0 && !s->io->poll(s->io->user)) { r->cancelled=1; return PPU_STOP; } kernel_sleep(s,100,0); continue; }
            if (rsx_pending(s) && !s->rsx_blocked) { if (++idle<100000) continue; }
            if (s->engine) {
                // Time does not pass for a title that waits for drawing in virtual time.
                if (engine_active(s)) { waits=0; kernel_sleep(s,20,0); continue; }
                if (!waits++) mark=engine_passes(s);
                if (engine_passes(s)-mark<2 && waits<100000) { kernel_sleep(s,20,0); continue; } // it may not have seen the last store
            }
            // Periodic devices alone must not hide a deadlock in virtual time.
            if ((!s->clock) && !spu_live(s) && next_deadline(s)!=UINT64_MAX && ++idle<200000) continue;
            // Parked PPU threads can still be released by a running SPU.
            if (spu_live(s)) {
                int moved=0;
                PpuStatus rc=spu_slice(s,1024,&moved);
                if (rc!=PPU_OK) return rc;
                if (s->io && s->io->poll && ++spins%256==0 && !s->io->poll(s->io->user)) { r->cancelled=1; return PPU_STOP; }
                // Virtual time follows the SPUs while no PPU thread runs.
                if (!s->clock) s->skipped_us+=moved?16:0;
                int ready=0;
                for (unsigned i=0;i<THREADS;i++) ready|=s->threads[i].state==READY;
                if (moved || ready) continue;
                uint64_t wait=spu_next_event(s),timer=next_deadline(s),now=guest_now(s);
                if (timer!=UINT64_MAX && (timer<=now || timer-now<wait)) wait=timer<=now?0:timer-now;
                if (wait==UINT64_MAX) { if (crew_probe(s)) continue; return PPU_DEADLOCK; }
                if (!s->clock) s->skipped_us+=wait;
                else if (s->io->idle && wait) kernel_sleep(s,wait>2000?2000:(uint32_t)wait,1);
                continue;
            }
            if (s->clock && timed_wait(s)) {
                if (s->io->poll && !s->io->poll(s->io->user)) { r->cancelled=1; return PPU_STOP; }
                continue;
            }
            return PPU_DEADLOCK;
        }
        idle=waits=0;
        if (r->steps>=s->budget) return PPU_BUDGET;
        if (next!=s->current) {
            // Conservatively drop reservations before another context can write.
            c->reserved_bytes=0;
            ++r->switches;
        }
        s->current=s->keeper=next;
    }
    return PPU_BUDGET;
}
