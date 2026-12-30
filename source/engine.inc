// SPDX-License-Identifier: MIT
// The RSX on its own thread. It consumes the FIFO, draws and presents while the
// PPU goes on. Interrupts, flip status and errors travel back through a ring that
// the emulation thread empties. That thread stops the RSX with engine_hold before
// it changes RSX state itself.
enum { ENGINE_NOTES=16, ENGINE_PACKETS=64 };
typedef struct { RsxStatus kind; uint32_t value; uint64_t time; } EngineNote;
typedef struct Engine {
    Session *session;
    PlatformThread *thread;
    Ppu cpu;                                // the RSX as an observer of guest memory
    uint32_t hold,busy,quit,blocked,cancel,wait,immediate;
    unsigned held,flips;                    // flips the title queued and has not seen
    uint64_t passes,work,presented,idle_us,busy_us,present_us;
    EngineNote note[ENGINE_NOTES];
    uint32_t head,tail;                     // written by the emulation thread, by the RSX thread
    // cellGcmSetFlip leaves the FIFO alone: flips happen when GET arrives at their offset.
    struct { uint32_t offset,id; } flip[4];
    uint32_t flip_head,flip_tail;           // written by the RSX thread, by the emulation thread
    RsxCounters counters;                   // copy taken at each flip
    HostLock counters_lock;
} Engine;
static uint32_t control_word(Engine *e,uint32_t at) { const uint32_t *p=(const uint32_t*)(const void*)ppu_at(&e->cpu,GCM_CONTROL+at,4); return p?__builtin_bswap32(__atomic_load_n(p,__ATOMIC_ACQUIRE)):0; }
static void set_control(Engine *e,uint32_t at,uint32_t v) { uint32_t *p=(uint32_t*)(void*)ppu_at(&e->cpu,GCM_CONTROL+at,4); if (p) __atomic_store_n(p,__builtin_bswap32(v),__ATOMIC_RELEASE); }
static int show_frame(Session *s,unsigned id);
// Shows display buffer id. Used by both threading modes, and measures what the frame cost.
static int show_buffer(Session *s,unsigned id) {
    if (!s->io) return 1;
    GuestReport *r=s->report;
    int adapt=s->io->gpu_fps && s->rsx->gpu;
    if (adapt && !s->pace.budget) pace_start(&s->pace,1000./s->io->gpu_fps,s->io->gpu_scale_least?s->io->gpu_scale_least:50,s->io->gpu_scale?s->io->gpu_scale:100);
    if (adapt && s->rsx->backend->order) s->rsx->backend->order(s->rsx,1); // the cost includes the GPU
    // Only the time spent on RSX work counts. Waiting for the title or the display is not cost.
    double busy=(double)(s->draw_us+platform_microseconds()-s->draw_begin)/1000;
    r->frame_busy_ms=busy;
    int ok=show_frame(s,id);
    if (adapt && busy>0 && pace_frame(&s->pace,busy)) { rsx_gpu_rescale(s->rsx,pace_percent(&s->pace)); r->scale_changes=s->pace.changes; }
    r->scale_now=adapt?pace_percent(&s->pace):s->io->gpu_scale?s->io->gpu_scale:100;
    s->draw_us=0; s->draw_begin=platform_microseconds();
    return ok;
}
static int show_frame(Session *s,unsigned id) {
    unsigned fw=0,fh=0,w=s->buffers[id].width,h=s->buffers[id].height;
    if (s->io->frame && s->rsx->gpu) {
        GpuPresent how=*s->io->frame(s->io->user,w,h);
        how.pitch=s->buffers[id].pitch;
        int rc=rsx_gpu_present(s->rsx,RSX_LOCAL,s->buffers[id].offset,w,h,&how);
        if (rc>0) { if (s->io->shown) s->io->shown(s->io->user); return 1; }
        if (!rc) return 0;
    }
    if (s->rsx->backend->sync) s->rsx->backend->sync(s->rsx);
    const uint8_t *frame=s->io->present_rgba && s->io->gpu_scale && (s->io->gpu_scale!=100 || s->io->gpu_fps)?rsx_gpu_frame(s->rsx,RSX_LOCAL,s->buffers[id].offset,&fw,&fh):NULL;
    if (frame) return s->io->present_rgba(s->io->user,frame,fw,fh);
    return !s->io->present || s->io->present(s->io->user,s->rsx->vram+s->buffers[id].offset,s->buffers[id].width,s->buffers[id].height,s->buffers[id].pitch);
}
static void engine_queue(Engine *e,uint32_t offset,uint32_t id) {
    e->flip[e->flip_tail%4].offset=offset; e->flip[e->flip_tail%4].id=id;
    __atomic_store_n(&e->flip_tail,e->flip_tail+1,__ATOMIC_RELEASE);
}
static void engine_note(Engine *e,RsxStatus kind,uint32_t value) {
    e->note[e->tail%ENGINE_NOTES]=(EngineNote){kind,value,platform_microseconds()};
    __atomic_store_n(&e->tail,e->tail+1,__ATOMIC_RELEASE);
}
static void engine_work(void *user) {
    Engine *e=user;
    Session *s=e->session;
    Rsx *x=s->rsx;
    unsigned quiet=0;
    while (!__atomic_load_n(&e->quit,__ATOMIC_ACQUIRE)) {
        int ran=0;
        __atomic_store_n(&e->busy,1,__ATOMIC_SEQ_CST);
        // A full ring means the emulation thread is behind: wait for it.
        if (!__atomic_load_n(&e->hold,__ATOMIC_SEQ_CST) && !__atomic_load_n(&e->wait,__ATOMIC_ACQUIRE) && e->tail-__atomic_load_n(&e->head,__ATOMIC_ACQUIRE)<ENGINE_NOTES-1) {
            uint64_t begin=s->draw_begin=platform_microseconds();
            int queued=__atomic_load_n(&e->flip_tail,__ATOMIC_ACQUIRE)!=e->flip_head;
            x->put=queued?e->flip[e->flip_head%4].offset:control_word(e,0);
            uint32_t from=x->get; uint64_t methods=x->counters.methods;
            uint32_t now=__atomic_exchange_n(&e->immediate,0,__ATOMIC_ACQ_REL); // a flip that does not wait for the FIFO
            if (now) { x->flip_buffer=now-1; queued=0; }
            RsxStatus rc=now?RSX_FLIP:rsx_run(x,ENGINE_PACKETS);
            if (rc==RSX_IDLE && queued) { x->flip_buffer=e->flip[e->flip_head%4].id; __atomic_store_n(&e->flip_head,e->flip_head+1,__ATOMIC_RELEASE); rc=RSX_FLIP; }
            ran=x->get!=from || x->counters.methods!=methods || rc==RSX_FLIP || rc==RSX_USER;
            if (rc==RSX_FLIP) {
                unsigned id=x->flip_buffer&7;
                if (!s->buffers[id].width) { __atomic_store_n(&e->wait,1,__ATOMIC_RELEASE); engine_note(e,RSX_UNSUPPORTED,id); }
                else {
                    host_lock(&e->counters_lock,2); e->counters=x->counters; host_unlock(&e->counters_lock);
                    uint64_t t=platform_microseconds();
                    if (!show_buffer(s,id)) __atomic_store_n(&e->cancel,1,__ATOMIC_RELEASE);
                    e->present_us+=platform_microseconds()-t;
                    ++e->presented;
                    engine_note(e,RSX_FLIP,id);
                }
            } else if (rc==RSX_USER) engine_note(e,rc,x->user_argument);
            else if (rc!=RSX_OK && rc!=RSX_IDLE && rc!=RSX_WAIT && rc!=RSX_STARVED) { __atomic_store_n(&e->wait,1,__ATOMIC_RELEASE); engine_note(e,rc,0); }
            set_control(e,8,x->ref); set_control(e,4,x->get);
            __atomic_store_n(&e->blocked,rc==RSX_WAIT || rc==RSX_STARVED,__ATOMIC_RELEASE);
            __atomic_add_fetch(&e->passes,1,__ATOMIC_RELEASE);
            __atomic_store_n(&e->work,x->counters.methods,__ATOMIC_RELAXED);
            if (ran) { uint64_t end=platform_microseconds(); s->draw_us+=end-s->draw_begin; __atomic_store_n(&e->busy_us,e->busy_us+end-begin,__ATOMIC_RELAXED); }
        }
        __atomic_store_n(&e->busy,0,__ATOMIC_SEQ_CST);
        if (ran) quiet=0; else if (++quiet<64) host_relax(); else platform_sleep(quiet<128?0:quiet<2048?20:200);
    }
}
static void engine_hold(Session *s) {
    Engine *e=s->engine;
    if (!e || e->held++) return;
    __atomic_store_n(&e->hold,1,__ATOMIC_SEQ_CST);
    for (unsigned n=0;__atomic_load_n(&e->busy,__ATOMIC_SEQ_CST);n++) if (n<200) host_relax(); else platform_sleep(n<400?0:20);
}
static void engine_release(Session *s) { Engine *e=s->engine; if (e && !--e->held) __atomic_store_n(&e->hold,0,__ATOMIC_SEQ_CST); }
static void engine_start(Session *s) {
    if (s->engine || !s->io || !s->io->rsx_thread || !(s->engine=calloc(1,sizeof *s->engine))) return;
    Engine *e=s->engine;
    e->session=s;
    ppu_init(&e->cpu,NULL,0,0);
    e->cpu.map=s->map; e->cpu.user=s;
    s->rsx->cpu=&e->cpu;
    if (!(e->thread=platform_thread(engine_work,e,0,PLATFORM_DEVICE))) { free(e); s->engine=NULL; s->rsx->cpu=&s->threads[0].cpu; }
    else s->report->rsx_thread=1;
}
static void engine_stop(Session *s) {
    Engine *e=s->engine;
    if (!e) return;
    __atomic_store_n(&e->quit,1,__ATOMIC_RELEASE);
    platform_join(e->thread);
    s->report->rsx_busy_us=e->busy_us; s->report->present_us=e->present_us;
    s->rsx->cpu=&s->threads[0].cpu;
    free(e);
    s->engine=NULL;
}
static int engine_idle(Engine *e,uint32_t put) { // everything up to put has been executed
    return !__atomic_load_n(&e->busy,__ATOMIC_SEQ_CST) && e->flip_tail==__atomic_load_n(&e->flip_head,__ATOMIC_ACQUIRE) && control_word(e,4)==put && e->head==__atomic_load_n(&e->tail,__ATOMIC_ACQUIRE);
}
static int engine_active(Session *s) {
    Engine *e=s->engine;
    if (!e) return 0;
    if (e->head!=__atomic_load_n(&e->tail,__ATOMIC_ACQUIRE)) return 1;
    if (__atomic_load_n(&e->blocked,__ATOMIC_ACQUIRE)) return 0;
    return control_word(e,4)!=control_word(e,0) || e->flip_tail!=__atomic_load_n(&e->flip_head,__ATOMIC_ACQUIRE) || __atomic_load_n(&e->busy,__ATOMIC_ACQUIRE);
}
// Handles what the RSX reported. Runs on the emulation thread between slices.
static PpuStatus engine_poll(Session *s) {
    Engine *e=s->engine;
    GuestReport *r=s->report;
    if (!e) return PPU_OK;
    while (e->head!=__atomic_load_n(&e->tail,__ATOMIC_ACQUIRE)) {
        EngineNote n=e->note[e->head%ENGINE_NOTES];
        __atomic_store_n(&e->head,e->head+1,__ATOMIC_RELEASE);
        if (n.kind==RSX_USER) { raise_interrupt(s,s->user_handler,n.value); continue; }
        if (n.kind==RSX_FLIP) {
            live_report(s);
            host_lock(&e->counters_lock,1); r->rsx=e->counters; host_unlock(&e->counters_lock);
            r->width=s->buffers[n.value].width; r->height=s->buffers[n.value].height;
            s->current_display=n.value;
            ++r->frames;
            if (e->flips) --e->flips;
            s->flip_status=0;
            s->last_flip=guest_now(s);
            raise_interrupt(s,s->flip_handler,1);
            if (!s->unbounded && r->frames>=600) return PPU_BUDGET;
            continue;
        }
        engine_hold(s); engine_release(s);
        return rsx_result(s,n.kind);
    }
    if (__atomic_load_n(&e->cancel,__ATOMIC_ACQUIRE)) { r->cancelled=1; return PPU_STOP; }
    return PPU_OK;
}
// A title that exits leaves its last frames in the FIFO.
static void engine_drain(Session *s) {
    Engine *e=s->engine;
    if (!e) return;
    uint64_t end=platform_microseconds()+2000000;
    while (platform_microseconds()<end && !e->cancel && !e->wait) {
        engine_poll(s);
        if (!engine_active(s) && engine_idle(e,control_word(e,0))) break;
        if (e->blocked && e->passes>4) break;
        platform_sleep(50);
    }
    engine_poll(s);
}
static uint64_t engine_passes(Session *s) { return s->engine?__atomic_load_n(&s->engine->passes,__ATOMIC_ACQUIRE):0; }
static uint64_t engine_methods(Session *s) { return s->engine?__atomic_load_n(&s->engine->work,__ATOMIC_RELAXED):s->rsx?s->rsx->counters.methods:0; }
static void engine_report(Session *s) { if (s->engine) { s->report->rsx_busy_us=__atomic_load_n(&s->engine->busy_us,__ATOMIC_RELAXED); s->report->present_us=__atomic_load_n(&s->engine->present_us,__ATOMIC_RELAXED); } }
