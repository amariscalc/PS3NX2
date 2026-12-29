// SPDX-License-Identifier: MIT
// Virtual time is measured in instruction ticks (one microsecond per tick).
static uint64_t guest_now(Session *s) { return s->skipped_us+s->report->steps; }
static void expire_waits(Session *s) {
    for (unsigned i=0;i<THREADS;i++) {
        GuestThread *t=s->threads+i;
        if (t->state==WAITING && t->deadline && t->deadline<=guest_now(s)) {
            // A timed-out event wait observes the pattern at expiry.
            if (t->blocked && t->output) {
                for (unsigned j=0;j<16;j++)
                    if (s->flags[j].id==t->blocked)
                        put64(&t->cpu,t->output,s->flags[j].pattern);
            }
            t->cpu.gpr[3]=t->blocked?0x8001000bu:0;
            t->deadline=0;
            t->blocked=0;
            t->state=READY;
        }
    }
}
static void advance_idle(Session *s) {
    uint64_t first=UINT64_MAX;
    for (unsigned i=0;i<THREADS;i++) {
        GuestThread *t=s->threads+i;
        if (t->state==READY) { first=0; break; }
        if (t->state==WAITING && t->deadline && t->deadline<first) first=t->deadline;
    }
    if (first!=UINT64_MAX && first>guest_now(s)) s->skipped_us+=first-guest_now(s);
    expire_waits(s);
}
static GuestThread *oldest(Session *s,unsigned id) {
    GuestThread *first=NULL;
    for (unsigned i=0;i<THREADS;i++) {
        GuestThread *t=s->threads+i;
        if (t->state==WAITING && t->blocked==id && (!first || t->ticket<first->ticket)) first=t;
    }
    return first;
}
static void wake(GuestThread *t) {
    t->blocked=0;
    t->deadline=0;
    t->state=READY;
}
static PpuStatus sync_call(Ppu *c,Session *s) {
    const unsigned busy=0x8001000au,invalid=0x80010002u;
    uint64_t *g=c->gpr,a=g[3],b=g[4],sc=g[11];
    GuestThread *self=s->threads+s->current;
    expire_waits(s);
    if (sc==147) return reply(c,79800000);
    if (sc==141 || sc==142) {
        if (a>(sc==141?86400000000ull:86400ull)) return reply(c,invalid);
        if (!a) s->yielded=1;
        else {
            self->deadline=guest_now(s)+a*(sc==142?1000000:1);
            self->state=WAITING;
        }
        return reply(c,0);
    }
    unsigned mutex=sc>=100 && sc<=104;
    if (sc==90 || sc==100) {
        if (!pointer(c,a,4,4) || !pointer(c,b,mutex?40:32,8)) return PPU_BAD_ADDRESS;
        uint32_t protocol,shared,rec=0;
        ppu_read32(c,b,&protocol);
        ppu_read32(c,b+(mutex?8:4),&shared);
        if (mutex) ppu_read32(c,b+4,&rec);
        if (shared!=0x200 || (protocol!=1 && protocol!=2)) return PPU_UNSUPPORTED;
        if (mutex && rec!=16 && rec!=32) return reply(c,invalid);
        if (!mutex && (!g[6] || g[6]>INT32_MAX || g[5]>g[6])) return reply(c,invalid);
        for (unsigned i=0;i<32;i++) if (!s->objects[i].id) {
            SyncObject *o=s->objects+i;
            *o=(SyncObject){.id=0x81000000u+(++s->serial),.mutex=mutex,.recursive=rec==16,
                            .count=mutex?0:(unsigned)g[5],.max=mutex?1:(unsigned)g[6]};
            ppu_write32(c,a,o->id);
            return reply(c,0);
        }
        return reply(c,0x80010001u);
    }
    SyncObject *o=NULL;
    for (unsigned i=0;i<32;i++) if (s->objects[i].id && s->objects[i].id==(unsigned)a &&
                                     s->objects[i].mutex==mutex) o=s->objects+i;
    if (!o) return reply(c,0x80010005u);
    if (sc==91 || sc==101) {
        if (o->owner || oldest(s,o->id)) return reply(c,busy);
        o->id=0;
    } else if (sc==114) {
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,b,o->count);
    } else if (sc==104) {
        if (o->owner!=self->id) return reply(c,0x80010009u);
        if (!--o->count) {
            GuestThread *next=oldest(s,o->id);
            o->owner=next?next->id:0;
            if (next) { o->count=1; wake(next); }
        }
    } else if (sc==94) {
        if (!b || b>INT32_MAX) return reply(c,invalid);
        unsigned waiting=0;
        for (unsigned i=0;i<THREADS;i++) waiting+=s->threads[i].blocked==o->id;
        if (b>o->max-o->count+waiting) return reply(c,busy);
        while (b && waiting) { wake(oldest(s,o->id)); --waiting; --b; }
        o->count+=(unsigned)b;
    } else if (mutex && (!o->owner || o->owner==self->id)) {
        if (o->owner && !o->recursive) return reply(c,0x80010008u);
        o->owner=self->id;
        ++o->count;
    } else if (!mutex && o->count) --o->count;
    else {
        if (sc==93 || sc==103) return reply(c,busy);
        if (b>86400000000ull) return reply(c,invalid);
        self->blocked=o->id;
        self->ticket=++s->tickets;
        self->deadline=b?guest_now(s)+b:0;
        self->state=WAITING;
    }
    return reply(c,0);
}
