// SPDX-License-Identifier: MIT
// SPUs on worker threads. The emulation thread owns all LV2 and SPURS state. It
// publishes the SPUs that may run, the workers execute them in slices, and an
// SPU that needs a service stops with `deferred` set until the emulation thread
// has performed it. Without workers every SPU runs in turns on that one thread,
// which is the reproducible mode.
enum { CREW_WORKERS=6, CREW_RUN=16, CREW_SLICE=4096, KERNEL_TAG=1 };
typedef struct { struct Crew *crew; PlatformThread *thread; unsigned index; uint64_t slices,steps,idle; } CrewWorker;
typedef struct Crew {
    Spu *run[CREW_RUN];           // written while no worker runs
    uint32_t count,hold,busy,quit,attention;
    unsigned workers,held;
    uint32_t code_full;           // translated code has to be thrown away
    uint64_t published,merged,time;
    unsigned calm;
    CrewWorker worker[CREW_WORKERS];
} Crew;
static HostLock *spu_lock(Spu *s) { return (HostLock*)(void*)s->lock; }
static void crew_alert(Crew *w) { __atomic_store_n(&w->attention,1,__ATOMIC_RELEASE); }
static void crew_work(void *user) {
    CrewWorker *self=user;
    Crew *w=self->crew;
    unsigned at=self->index,quiet=0;
    while (!__atomic_load_n(&w->quit,__ATOMIC_ACQUIRE)) {
        int ran=0;
        // Announce first, look at hold second; the emulation thread does the reverse.
        __atomic_add_fetch(&w->busy,1,__ATOMIC_SEQ_CST);
        if (!__atomic_load_n(&w->hold,__ATOMIC_SEQ_CST)) for (unsigned i=0;i<w->count && !ran;i++) {
            Spu *spu=w->run[(at+i)%w->count];
            if (__atomic_load_n(&spu->deferred,__ATOMIC_ACQUIRE) || !host_try(spu_lock(spu),self->index+2)) continue;
            if (!spu->deferred && spu->state==SPU_RUNNING) {
                uint64_t before=spu->own.steps;
                spu->lane=self->index+2;
                SpuStatus rc=spu_run(spu,CREW_SLICE);
                spu->lane=0;
                uint64_t steps=spu->own.steps-before;
                __atomic_store_n(&self->steps,self->steps+steps,__ATOMIC_RELAXED);
                if (rc) { spu->fault=(uint32_t)rc; __atomic_store_n(&spu->deferred,1,__ATOMIC_RELEASE); }
                if (spu->deferred || spu->state!=SPU_RUNNING) { __atomic_store_n(&spu->deferred,1,__ATOMIC_RELEASE); crew_alert(w); }
                if (!steps && spu->passes<1000) ++spu->passes;
                if (steps) spu->passes=0;
                ran=steps!=0;
                if (ran) at=(at+i)%w->count; // stay with the same SPU while it makes progress
            }
            host_unlock(spu_lock(spu));
        }
        __atomic_sub_fetch(&w->busy,1,__ATOMIC_SEQ_CST);
        if (ran) { quiet=0; __atomic_store_n(&self->slices,self->slices+1,__ATOMIC_RELAXED); }
        else {
            at++;
            __atomic_store_n(&self->idle,self->idle+1,__ATOMIC_RELAXED);
            if (++quiet<64) host_relax(); else platform_sleep(quiet<128?0:quiet<1024?20:200);
        }
    }
}
// Stops the workers between slices. Nests.
static void crew_hold(Session *s) {
    Crew *w=s->crew;
    if (!w || w->held++) return;
    __atomic_store_n(&w->hold,1,__ATOMIC_SEQ_CST);
    for (unsigned n=0;__atomic_load_n(&w->busy,__ATOMIC_SEQ_CST);n++) if (n<200) host_relax(); else platform_sleep(0);
}
static void crew_release(Session *s) {
    Crew *w=s->crew;
    if (w && !--w->held) __atomic_store_n(&w->hold,0,__ATOMIC_SEQ_CST);
}
static void crew_stop(Session *s) {
    Crew *w=s->crew;
    if (!w) return;
    __atomic_store_n(&w->quit,1,__ATOMIC_RELEASE);
    for (unsigned i=0;i<w->workers;i++) platform_join(w->worker[i].thread);
    free(w);
    s->crew=NULL;
}
static void crew_start(Session *s) { // with the first SPU
    unsigned want=s->io?s->io->spu_workers:0;
    if (s->crew || !want || (s->spu_jit && !spu_jit_shareable(s->spu_jit))) return;
    if (!(s->crew=calloc(1,sizeof *s->crew))) return;
    if (want>CREW_WORKERS) want=CREW_WORKERS;
    s->crew->held=s->crew->hold=1; // the call that creates the SPU releases them
    spu_prepare();
    for (unsigned i=0;i<want;i++) {
        CrewWorker *k=s->crew->worker+i;
        k->crew=s->crew; k->index=i;
        if (!(k->thread=platform_thread(crew_work,k,i,PLATFORM_COMPUTE))) break;
        ++s->crew->workers;
    }
    if (!s->crew->workers) { free(s->crew); s->crew=NULL; }
    else s->report->spu_workers=s->crew->workers;
}
static void crew_merge(Session *s,Spu *spu) { // while the SPU does not run
    SpuStats *a=&s->report->spu,*b=&spu->own;
    a->steps+=b->steps; a->native_steps+=b->native_steps; a->get_bytes+=b->get_bytes; a->put_bytes+=b->put_bytes;
    a->received+=b->received; a->sent+=b->sent; a->dma_commands+=b->dma_commands; a->dma_lists+=b->dma_lists;
    a->atomics+=b->atomics; a->atomic_failures+=b->atomic_failures; a->signals+=b->signals; a->stalls+=b->stalls;
    if (b->max_queue>a->max_queue) a->max_queue=b->max_queue;
    if (b->steps) { a->pc=b->pc; a->opcode=b->opcode; }
    uint64_t cap=a->limit?a->limit:1000000;
    *b=(SpuStats){.limit=cap==UINT64_MAX?cap:cap>a->steps?cap-a->steps:1,.pc=b->pc,.opcode=b->opcode};
}
