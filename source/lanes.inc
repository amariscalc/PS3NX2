// SPDX-License-Identifier: MIT
// Guest PPU threads on several host threads. The console has two hardware threads; a lane is one of them. The
// emulation thread is the first lane and also runs the devices. Everything outside of guest code (LV2, library
// functions, scheduling) happens under one kernel lock, so those parts see the same single threaded world as
// before. Guest memory needs no lock: atomics, barriers and code versions already work between host threads.
enum { LANES=3, LANE_QUANTUM=8192, LANE_TAG=16 };
typedef struct { struct Lanes *all; PlatformThread *thread; PpuCache *cache; unsigned index; uint32_t inside; uint64_t steps,native,runs,idle; PpuCacheStats seen; } Lane;
typedef struct Lanes {
    Session *session;
    HostLock kernel;
    uint32_t quit,hold;
    unsigned count,holders;
    PpuStatus failure; unsigned failed; // first lane error, for the emulation thread
    uint32_t main_inside;
    Lane lane[LANES];
} Lanes;
static PpuStatus io(Ppu *,uint32_t,int,uint32_t *);
static __thread unsigned lane_self; // 0 on the emulation thread
static uint32_t *lane_flag(Lanes *l) { return lane_self?&l->lane[lane_self-1].inside:&l->main_inside; }
static void kernel_enter(Session *s) {
    Lanes *l=s->lanes;
    if (!l) return;
    __atomic_store_n(lane_flag(l),0,__ATOMIC_SEQ_CST); // from here on no guest memory is touched without the lock
    host_lock(&l->kernel,LANE_TAG+lane_self);
}
static void kernel_leave(Session *s,int to_guest) {
    Lanes *l=s->lanes;
    if (!l) return;
    if (to_guest) __atomic_store_n(lane_flag(l),1,__ATOMIC_SEQ_CST);
    host_unlock(&l->kernel);
}
static void kernel_breathe(Session *s) { // lets waiting lanes in
    Lanes *l=s->lanes;
    if (!l || !__atomic_load_n(&l->kernel.want,__ATOMIC_RELAXED)) return;
    host_unlock(&l->kernel);
    for (unsigned n=0;n<200 && !__atomic_load_n(&l->kernel.owner,__ATOMIC_RELAXED) && __atomic_load_n(&l->kernel.want,__ATOMIC_RELAXED);n++) host_relax();
    host_lock(&l->kernel,LANE_TAG+lane_self);
    s->current=s->keeper;
}
static void kernel_sleep(Session *s,uint32_t us,int idle) { // idle: the front end may do its own work meanwhile
    Lanes *l=s->lanes;
    unsigned current=s->current; int yielded=s->yielded; // others run services meanwhile
    if (l) host_unlock(&l->kernel);
    if (idle && s->io && s->io->idle) s->io->idle(s->io->user,us); else platform_sleep(us);
    if (l) { host_lock(&l->kernel,LANE_TAG+lane_self); s->current=current; s->yielded=yielded; }
}
// Guest memory is about to go away. The caller holds the kernel lock, so lanes inside of a service are harmless.
static void lanes_hold(Session *s) {
    Lanes *l=s->lanes;
    if (!l || l->holders++) return;
    __atomic_store_n(&l->hold,1,__ATOMIC_SEQ_CST);
    for (unsigned k=0;k<=l->count;k++) {
        uint32_t *flag=k?&l->lane[k-1].inside:&l->main_inside;
        for (unsigned n=0;k!=lane_self && __atomic_load_n(flag,__ATOMIC_SEQ_CST);n++) if (n<500) host_relax(); else platform_sleep(0);
    }
}
static void lanes_release(Session *s) { Lanes *l=s->lanes; if (l && !--l->holders) __atomic_store_n(&l->hold,0,__ATOMIC_SEQ_CST); }
static unsigned lanes_busy(const Session *s) { unsigned n=0; for (unsigned i=0;s->lanes && i<THREADS;i++) n+=s->threads[i].lane!=0; return n; }
// The most urgent thread nobody runs. Equal ones take turns.
static GuestThread *lane_pick(Session *s) {
    GuestThread *best=NULL;
    for (unsigned i=0;i<THREADS;i++) {
        GuestThread *t=s->threads+i;
        if (t->state!=READY || t->lane || i==s->keeper) continue; // the emulation thread keeps the one it has
        if (!best || t->priority<best->priority || (t->priority==best->priority && t->turn_at<best->turn_at)) best=t;
    }
    return best;
}
static void lane_work(void *user) {
    Lane *self=user;
    Lanes *l=self->all;
    Session *s=l->session;
    unsigned quiet=0;
    lane_self=self->index;
    while (!__atomic_load_n(&l->quit,__ATOMIC_ACQUIRE)) {
        GuestThread *t=NULL;
        host_lock(&l->kernel,LANE_TAG+lane_self);
        if (!l->hold && !l->failure && !s->stopping && s->report->steps<s->budget && (t=lane_pick(s))) {
            t->lane=self->index; t->turn_at=++s->turn_clock; t->yield=0;
            t->cpu.io=s->active?io:NULL;
            uint64_t before=t->cpu.steps;
            kernel_leave(s,1);
            PpuStatus rc=PPU_OK;
            // A thread keeps its lane while it computes. Services return here, so a parked one leaves at once.
            for (unsigned q=0;q<4 && !rc && !t->yield && !__atomic_load_n(&l->hold,__ATOMIC_SEQ_CST) && !__atomic_load_n(&l->quit,__ATOMIC_RELAXED);q++)
                rc=ppu_cache_run(self->cache,&t->cpu,LANE_QUANTUM);
            kernel_enter(s);
            t->lane=0; t->cpu.reserved_bytes=0;
            uint64_t ran=t->cpu.steps-before;
            self->steps+=ran; s->report->steps+=ran; ++self->runs;
            self->seen=*ppu_cache_stats(self->cache);
            if (rc && !l->failure) { l->failure=rc; l->failed=(unsigned)(t-s->threads); }
        } else ++self->idle;
        host_unlock(&l->kernel);
        if (t) quiet=0; else if (++quiet<32) host_relax(); else platform_sleep(quiet<64?0:quiet<2048?20:200);
    }
}
static void lanes_start(Session *s) { // needs the host clock: virtual time counts the instructions of one thread
    unsigned want=s->io?s->io->ppu_lanes:0;
    if (!want || !s->clock) return;
    if (want>LANES) want=LANES;
    Lanes *l=calloc(1,sizeof *l);
    if (!l) return;
    l->session=s;
    s->lanes=l;
    host_lock(&l->kernel,LANE_TAG); // the scheduler holds it except inside of guest code
    for (unsigned i=0;i<want;i++) {
        Lane *k=l->lane+i;
        k->all=l; k->index=i+1;
        if (!(k->cache=ppu_cache_create())) break;
        if (s->io->ppu_interpreter) ppu_cache_interpret(k->cache);
        if (!(k->thread=platform_thread(lane_work,k,i,PLATFORM_COMPUTE))) { ppu_cache_destroy(k->cache); k->cache=NULL; break; }
        ++l->count;
    }
    s->report->ppu_lanes=l->count+1;
}
static void lanes_stop(Session *s) {
    Lanes *l=s->lanes;
    if (!l) return;
    __atomic_store_n(&l->quit,1,__ATOMIC_RELEASE);
    host_unlock(&l->kernel);
    for (unsigned i=0;i<l->count;i++) {
        platform_join(l->lane[i].thread);
        s->report->lane_steps[i+1]=l->lane[i].steps;
        ppu_cache_destroy(l->lane[i].cache);
    }
    s->lanes=NULL;
    free(l);
}
