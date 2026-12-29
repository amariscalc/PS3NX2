// SPDX-License-Identifier: MIT
static int matches(uint64_t pattern,uint64_t bits,unsigned mode) {
    return mode&1 ? (pattern&bits)==bits : (pattern&bits)!=0;
}
static void consume_flag(EventFlag *f,GuestThread *t) {
    if (t->output) put64(&t->cpu,t->output,f->pattern);
    if (t->mode&16) f->pattern&=~t->bits;
    if (t->mode&32) f->pattern=0;
}
static uint32_t flag_set(Session *s,uint32_t id,uint64_t bits) { // also reached from SPU threads
    EventFlag *f=NULL;
    for (unsigned i=0;i<FLAGS;i++) if (id && s->flags[i].id==id) f=s->flags+i;
    if (!f) return E_SRCH;
    f->pattern|=bits;
    for (;;) {
        GuestThread *next=NULL;
        for (unsigned i=0;i<THREADS;i++) {
            GuestThread *t=s->threads+i;
            if (t->state==WAITING && t->blocked==f->id && matches(f->pattern,t->bits,t->mode) &&
                (!next || next->ticket>t->ticket)) next=t;
        }
        if (!next) return 0;
        consume_flag(f,next);
        wake(next);
    }
}
static PpuStatus event_call(Ppu *c,Session *s) {
    const unsigned busy=0x8001000au,invalid=0x80010002u;
    uint64_t *g=c->gpr,sc=g[11],a=g[3],b=g[4];
    expire_waits(s);
    if (sc==82) {
        if (!pointer(c,a,4,4) || !pointer(c,b,32,8)) return PPU_BAD_ADDRESS;
        uint32_t protocol,shared,type;
        ppu_read32(c,b,&protocol);
        ppu_read32(c,b+4,&shared);
        ppu_read32(c,b+20,&type);
        if (shared!=512 || (protocol!=1 && protocol!=2)) return PPU_UNSUPPORTED;
        if (type!=0x10000 && type!=0x20000) return reply(c,invalid);
        for (unsigned i=0;i<FLAGS;i++) if (!s->flags[i].id) {
            EventFlag *f=s->flags+i;
            *f=(EventFlag){0x98000000u+(++s->serial),type==0x10000,g[5]};
            ppu_write32(c,a,f->id);
            return reply(c,0);
        }
        return reply(c,0x80010001u);
    }
    if (sc==85 || sc==86) {
        if (g[6] && !pointer(c,g[6],8,8)) return PPU_BAD_ADDRESS;
        unsigned mode=(unsigned)g[5];
        if (((mode&15)!=1 && (mode&15)!=2) ||
            (mode&~63u) || (mode&48u)==48u) {
            if (g[6]) put64(c,g[6],0);
            return reply(c,invalid);
        }
    }
    EventFlag *f=NULL;
    for (unsigned i=0;i<FLAGS;i++)
        if (s->flags[i].id && s->flags[i].id==(unsigned)a) f=s->flags+i;
    if (!f) {
        if ((sc==85 || sc==86) && g[6]) put64(c,g[6],0);
        return reply(c,0x80010005u);
    }
    if (sc==83) {
        if (oldest(s,f->id)) return reply(c,busy);
        f->id=0;
    } else if (sc==139) {
        if (!pointer(c,b,8,8)) return PPU_BAD_ADDRESS;
        put64(c,(uint32_t)b,f->pattern);
    } else if (sc==118) f->pattern&=b;
    else if (sc==132) {
        if (b && !pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        unsigned n=0;
        GuestThread *t;
        while ((t=oldest(s,f->id))) {
            if (t->output) put64(c,t->output,f->pattern);
            t->cpu.gpr[3]=0x80010013u;
            wake(t);
            ++n;
        }
        if (b) ppu_write32(c,b,n);
    } else if (sc==87) flag_set(s,f->id,b);
    else {
        unsigned mode=(unsigned)g[5];
        GuestThread *t=s->threads+s->current;
        t->output=(uint32_t)g[6];
        t->mode=mode;
        t->bits=b;
        if (matches(f->pattern,b,mode)) consume_flag(f,t);
        else {
            if (sc==86) {
                if (t->output) put64(c,t->output,0);
                return reply(c,busy);
            }
            if (f->single && oldest(s,f->id)) return reply(c,0x80010009u);
            park(s,t,f->id,g[7]);
        }
    }
    return reply(c,0);
}
