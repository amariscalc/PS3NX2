// SPDX-License-Identifier: MIT
// Mutexes, semaphores, condition variables, reader/writer locks and timers.
// Waiters are served in arrival order.
static int queue_send(Session *s,unsigned id,const QueueEvent *event);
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
static void park(Session *s,GuestThread *t,unsigned id,uint64_t timeout) {
    uint64_t now=guest_now(s);
    t->blocked=id;
    t->ticket=++s->tickets;
    t->deadline=!timeout?0:timeout>UINT64_MAX-now?UINT64_MAX:now+timeout;
    t->state=WAITING;
}
static SyncObject *find_object(Session *s,uint32_t id,unsigned kind) {
    SyncObject *o=s->objects+(id&(OBJECTS-1));
    return id && o->id==id && o->kind==kind?o:NULL;
}
static SyncObject *new_object(Session *s,unsigned kind) {
    for (unsigned i=0;i<OBJECTS;i++) if (!s->objects[i].id) {
        s->objects[i]=(SyncObject){.id=0x80000000u|kind<<24|(++s->serial&0x1fff)<<11|i,.kind=kind};
        return s->objects+i;
    }
    return NULL;
}
// The guest-visible part of a lightweight mutex mirrors the owner.
static void mirror(Session *s,const SyncObject *o) {
    if (!o->guest) return;
    Ppu *c=&s->threads[0].cpu;
    ppu_write32(c,o->guest,o->owner?o->owner:0xffffffffu);
    ppu_write32(c,o->guest+12,o->count?o->count-1:0);
}
static void grant(Session *s,SyncObject *o,GuestThread *t) {
    o->owner=t->id;
    o->count=t->rejoin_count?t->rejoin_count:1;
    t->rejoin_count=0;
    mirror(s,o);
}
static void release(Session *s,SyncObject *o) {
    GuestThread *next=oldest(s,o->id);
    o->owner=o->count=0;
    if (next) { wake(next); grant(s,o,next); }
    else mirror(s,o);
}
// Leaving a condition wait always reacquires the mutex first.
static void leave_condition(Session *s,GuestThread *t,uint32_t rc) {
    SyncObject *m=find_object(s,t->rejoin,MUTEX);
    t->rejoin=0;
    t->cpu.gpr[3]=rc;
    if (!m || !m->owner) { wake(t); if (m) grant(s,m,t); }
    else park(s,t,m->id,0);
}
static void expire_waits(Session *s) {
    audio_events(s);
    uint64_t now=guest_now(s);
    for (unsigned i=0;i<TIMERS;i++) {
        GuestTimer *t=s->timers+i;
        while (t->id && t->running && t->expire<=now) {
            QueueEvent e={{t->name,t->data[0],t->data[1],t->expire}};
            queue_send(s,t->queue,&e); // a full queue drops the tick
            if (!t->period) t->running=0;
            else t->expire+=t->period;
        }
    }
    for (unsigned i=0;i<THREADS;i++) {
        GuestThread *t=s->threads+i;
        if (t->state!=WAITING || !t->deadline || t->deadline>now) continue;
        if (t->repeat) { t->repeat=0; t->cpu.pc-=4; wake(t); continue; } // back to the system call
        if (t->rejoin) { leave_condition(s,t,E_TIMEDOUT); continue; }
        // A timed-out event wait observes the pattern at expiry.
        if (t->blocked && t->output) for (unsigned j=0;j<FLAGS;j++)
            if (s->flags[j].id==t->blocked) put64(&t->cpu,t->output,s->flags[j].pattern);
        t->cpu.gpr[3]=t->blocked?E_TIMEDOUT:0;
        wake(t);
    }
}
static uint64_t next_deadline(Session *s) {
    uint64_t first=UINT64_MAX;
    for (unsigned i=0;i<THREADS;i++) {
        GuestThread *t=s->threads+i;
        if (t->state==WAITING && t->deadline && t->deadline<first) first=t->deadline;
    }
    for (unsigned i=0;i<TIMERS;i++) if (s->timers[i].id && s->timers[i].running && s->timers[i].expire<first) first=s->timers[i].expire;
    if (audio_running(s) && audio_due(s)<first) first=audio_due(s);
    if (s->next_vblank && s->vblank_handler && s->next_vblank<first) first=s->next_vblank;
    return first;
}
static int timed_wait(Session *s) { return next_deadline(s)!=UINT64_MAX; }
static void advance_idle(Session *s) {
    int ready=0;
    for (unsigned i=0;i<THREADS;i++) ready|=s->threads[i].state==READY;
    if (!ready && !spu_live(s)) {
        uint64_t first=next_deadline(s),now=guest_now(s);
        if (first!=UINT64_MAX && first>now && (s->clock || !engine_active(s)) && !media_active(s)) { // virtual time stands still while the RSX draws
            if (!s->clock) s->skipped_us+=first-now;
            else if (s->io->idle && !lanes_busy(s)) kernel_sleep(s,first-now>2000?2000:(uint32_t)(first-now),1);
        }
    }
    expire_waits(s);
}

static uint32_t lock_mutex(Session *s,SyncObject *o,uint64_t timeout,int wait) {
    GuestThread *self=s->threads+s->current;
    if (o->owner==self->id) {
        if (!o->recursive) return E_DEADLK;
        ++o->count;
        mirror(s,o);
        return 0;
    }
    if (!o->owner) { grant(s,o,self); return 0; }
    if (!wait) return E_BUSY;
    park(s,self,o->id,timeout);
    return 0;
}
static uint32_t unlock_mutex(Session *s,SyncObject *o) {
    if (o->owner!=s->threads[s->current].id) return E_PERM;
    if (o->count>1) { --o->count; mirror(s,o); }
    else release(s,o);
    return 0;
}
static uint32_t wait_condition(Session *s,SyncObject *o,uint64_t timeout) {
    GuestThread *self=s->threads+s->current;
    SyncObject *m=find_object(s,o->mutex,MUTEX);
    if (!m || m->owner!=self->id) return E_PERM;
    self->rejoin=m->id;
    self->rejoin_count=m->count;
    release(s,m);
    park(s,self,o->id,timeout);
    return 0;
}
static uint32_t signal_condition(Session *s,SyncObject *o,int all,uint32_t only) {
    GuestThread *t;
    if (only) {
        for (unsigned i=0;i<THREADS;i++) {
            t=s->threads+i;
            if (t->state!=UNUSED && t->id==only) {
                if (t->state!=WAITING || t->blocked!=o->id) return E_PERM;
                leave_condition(s,t,0);
                return 0;
            }
        }
        return E_SRCH;
    }
    while ((t=oldest(s,o->id))) { leave_condition(s,t,0); if (!all) break; }
    return 0;
}

static PpuStatus sync_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4],sc=g[11];
    GuestThread *self=s->threads+s->current;
    expire_waits(s);
    if (sc==147) return reply(c,79800000);
    if (sc==141 || sc==142) {
        uint64_t us=sc==142?(a&UINT32_MAX)*1000000:a;
        if (!us) s->yielded=1;
        else park(s,self,0,us);
        return reply(c,0);
    }
    SyncObject *o=NULL;
    if (sc==90 || sc==100 || sc==120) {
        int mutex=sc==100;
        if (!pointer(c,a,4,4) || !pointer(c,b,mutex?40:32,8)) return PPU_BAD_ADDRESS;
        uint32_t protocol=get32(c,b),shared=get32(c,b+(mutex?8:4)),recursive=mutex?get32(c,b+4):0;
        if (shared!=0x200) return PPU_UNSUPPORTED; // process shared objects need IPC keys
        if (protocol<1 || protocol>3) return reply(c,E_INVAL);
        if (mutex && recursive!=16 && recursive!=32) return reply(c,E_INVAL);
        if (sc==90 && (!g[6] || g[6]>INT32_MAX || g[5]>g[6])) return reply(c,E_INVAL);
        o=new_object(s,mutex?MUTEX:sc==90?SEMAPHORE:RWLOCK);
        if (!o) return reply(c,E_AGAIN);
        o->recursive=recursive==16;
        o->count=sc==90?(unsigned)g[5]:0;
        o->max=sc==90?(unsigned)g[6]:1;
        ppu_write32(c,a,o->id);
        return reply(c,0);
    }
    if (sc==105) {
        SyncObject *m=find_object(s,(uint32_t)b,MUTEX);
        if (!pointer(c,a,4,4)) return PPU_BAD_ADDRESS;
        if (!m) return reply(c,E_SRCH);
        o=new_object(s,CONDITION);
        if (!o) return reply(c,E_AGAIN);
        o->mutex=m->id;
        ppu_write32(c,a,o->id);
        return reply(c,0);
    }
    if (sc>=70 && sc<=76) {
        GuestTimer *t=NULL;
        for (unsigned i=0;i<TIMERS && !t;i++) if (sc==70?!s->timers[i].id:s->timers[i].id==(uint32_t)a && a) t=s->timers+i;
        if (!t) return reply(c,sc==70?E_AGAIN:E_SRCH);
        switch (sc) {
        case 70:
            if (!pointer(c,a,4,4)) return PPU_BAD_ADDRESS;
            *t=(GuestTimer){.id=0x11000000u+(++s->serial)};
            ppu_write32(c,a,t->id);
            break;
        case 71: if (t->queue) return reply(c,E_ISCONN); t->id=0; break;
        case 72:
            if (!pointer(c,b,24,8)) return PPU_BAD_ADDRESS;
            put64(c,(uint32_t)b,t->expire); put64(c,(uint32_t)b+8,t->period);
            ppu_write32(c,b+16,t->running); ppu_write32(c,b+20,0);
            break;
        case 73: {
            uint64_t now=guest_now(s),period=g[5];
            if (period && period<100) return reply(c,E_INVAL);
            if (!t->queue) return reply(c,E_NOTCONN);
            if (t->running) return reply(c,E_BUSY);
            if (!period && now>=b) return reply(c,E_TIMEDOUT);
            t->period=period;
            t->expire=!period?b:!b?now+period:b+period;
            if (period && t->expire<now) t->expire+=(now-t->expire+period-1)/period*period;
            t->running=1;
            break;
        }
        case 74: t->running=0; break;
        case 75:
            if (t->queue) return reply(c,E_ISCONN);
            t->queue=0;
            for (unsigned i=0;i<QUEUES;i++) if (b && s->queues[i].id==(uint32_t)b) t->queue=(uint32_t)b;
            if (!t->queue) return reply(c,E_SRCH);
            t->name=g[5]?g[5]:(1ull<<32)|t->id;
            t->data[0]=g[6];
            t->data[1]=g[7];
            break;
        case 76:
            if (!t->queue) return reply(c,E_NOTCONN);
            t->running=0;
            t->queue=0;
        }
        return reply(c,0);
    }
    unsigned kind=sc>=100 && sc<=104?MUTEX:sc>=106 && sc<=110?CONDITION:(sc>=121 && sc<=127) || sc==148?RWLOCK:SEMAPHORE;
    o=find_object(s,(uint32_t)a,kind);
    if (!o) return reply(c,E_SRCH);
    switch (sc) {
    case 91: case 101: case 106: case 121:
        if (o->owner || (kind==RWLOCK && o->count) || oldest(s,o->id)) return reply(c,E_BUSY);
        if (kind==MUTEX) for (unsigned i=0;i<OBJECTS;i++)
            if (s->objects[i].id && s->objects[i].kind==CONDITION && s->objects[i].mutex==o->id) return reply(c,E_PERM);
        o->id=0;
        break;
    case 114:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,b,o->count);
        break;
    case 102: case 103: return reply(c,lock_mutex(s,o,b,sc==102));
    case 104: return reply(c,unlock_mutex(s,o));
    case 107: return reply(c,wait_condition(s,o,b));
    case 108: case 109: return reply(c,signal_condition(s,o,sc==109,0));
    case 110: return reply(c,signal_condition(s,o,0,(uint32_t)b));
    case 94: {
        if (!b || b>INT32_MAX) return reply(c,E_INVAL);
        unsigned waiting=0;
        for (unsigned i=0;i<THREADS;i++) waiting+=s->threads[i].state==WAITING && s->threads[i].blocked==o->id;
        if (b>(uint64_t)o->max-o->count+waiting) return reply(c,E_BUSY);
        while (b && waiting) { wake(oldest(s,o->id)); --waiting; --b; }
        o->count+=(unsigned)b;
        break;
    }
    case 92: case 93:
        if (o->count) --o->count;
        else if (sc==93) return reply(c,E_BUSY);
        else park(s,self,o->id,b);
        break;
    // Reader/writer lock: owner is the writer, count the active readers.
    case 122: case 123:
        if (o->owner==self->id) return reply(c,E_DEADLK);
        if (!o->owner && !oldest(s,o->id)) ++o->count;
        else if (sc==123) return reply(c,E_BUSY);
        else { self->mode=1; park(s,self,o->id,b); }
        break;
    case 125: case 126: case 148:
        if (o->owner==self->id) return reply(c,E_DEADLK);
        if (!o->owner && !o->count) o->owner=self->id;
        else if (sc!=125) return reply(c,E_BUSY);
        else { self->mode=2; park(s,self,o->id,b); }
        break;
    case 124: case 127: {
        if (sc==124) { if (!o->count) return reply(c,E_PERM); --o->count; }
        else { if (o->owner!=self->id) return reply(c,E_PERM); o->owner=0; }
        GuestThread *t;
        while (!o->owner && (t=oldest(s,o->id))) {
            if (t->mode==1) { ++o->count; wake(t); }
            else { if (!o->count) { o->owner=t->id; wake(t); } break; }
        }
        break;
    }
    default: return PPU_UNSUPPORTED;
    }
    return reply(c,0);
}
