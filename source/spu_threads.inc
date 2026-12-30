// SPDX-License-Identifier: MIT
// LV2 SPU services: images, thread groups, events and RawSPU management.
// crew.inc runs them on worker threads, or in turns on this one.
enum { GROUPS=8, SPUS_PER_GROUP=8, IMAGES=16, SEGMENTS=32, SPU_QUEUES=32, SPU_PORTS=64, USABLE_SPUS=6 };
enum { SEG_COPY=1, SEG_FILL=2, SEG_INFO=4 };
enum { G_CREATED, G_INITIALIZED, G_RUNNING };
enum { JOIN_GROUP_EXIT=1, JOIN_ALL_EXIT=2, JOIN_TERMINATED=4 };
#define SPU_EVENT_USER UINT64_C(0xffffffff53505501)
#define SPU_EVENT_RUN UINT64_C(0xffffffff53505500)
#define E_STAT 0x8001000fu
#define E_FAULT 0x8001000du
#define E_NOEXEC 0x80010007u
typedef struct { uint32_t type,ls,size,address; } SpuSegment;
typedef struct { uint32_t id,entry; unsigned count; SpuSegment segment[SEGMENTS]; uint8_t *data; size_t size; } SpuImage;
typedef struct {
    Session *session;
    struct SpuGroup *group;
    Spu *spu;
    uint32_t id,number,entry,exit_status;
    int exited;
    uint64_t argument[4];
    SpuImage image; // private copy of the segment list
    struct { uint32_t number,queue; } queue[SPU_QUEUES];
    uint32_t port[SPU_PORTS];
} SpuThread;
typedef struct SpuGroup {
    uint32_t id,type;
    int priority,state,suspended;
    unsigned size,count,running;
    uint32_t cause,status;
    unsigned waiter;        // PPU thread index plus one
    int waiting;            // SPU index plus one parked in an event queue receive
    uint32_t run_queue,exception_queue;
    uint64_t served;
    SpuThread *thread[SPUS_PER_GROUP];
    int8_t map[256];
    char name[32];
} SpuGroup;
struct SpuSystem {
    SpuGroup *group[GROUPS];
    SpuImage *image[IMAGES];
    unsigned groups_made;
    uint64_t clock;
};
static void put16g(Ppu *,uint32_t,uint32_t);
static int spurs_live(const Session *);
static int spurs_ready(Session *);
static PpuStatus spurs_slice(Session *,unsigned,unsigned *);
static PpuStatus spurs_schedule(Session *,struct Spurs *,unsigned *);
static void spurs_release(Session *);
static uint32_t flag_set(Session *s,uint32_t id,uint64_t bits);

static void spu_blame(Session *s,SpuStatus rc) {
    if (!s->report->spu_error) s->report->spu_error=rc==SPU_INVALID?"invalid SPU DMA command, address or channel value":rc==SPU_UNKNOWN?"unknown SPU instruction or channel":rc==SPU_LIMIT?"SPU step limit":NULL;
}
static EventQueue *find_queue(Session *s,uint32_t id) {
    for (unsigned i=0;i<QUEUES;i++) if (id && s->queues[i].id==id) return s->queues+i;
    return NULL;
}
static SpuGroup *find_group(Session *s,uint32_t id) {
    for (unsigned i=0;i<GROUPS;i++) if (s->spus->group[i] && s->spus->group[i]->id==id) return s->spus->group[i];
    return NULL;
}
static SpuThread *find_spu(Session *s,uint32_t id) {
    SpuGroup *g=find_group(s,0x04000000u|(id&0xffffff));
    unsigned i=id>>24;
    return g && i<g->count?g->thread[i]:NULL;
}
static SpuImage *find_image(Session *s,uint32_t id) {
    for (unsigned i=0;i<IMAGES;i++) if (s->spus->image[i] && s->spus->image[i]->id==id) return s->spus->image[i];
    return NULL;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
// Segment list of a 32 bit SPU ELF. Addresses are offsets into the file.
static uint32_t spu_elf(const uint8_t *p,size_t n,SpuImage *image) {
    if (n<52 || memcmp(p,"\177ELF\1\2",6) || (p[18]<<8|p[19])!=23) return E_NOEXEC;
    uint32_t at=be32(p+28),size=(uint32_t)p[42]<<8|p[43],count=(uint32_t)p[44]<<8|p[45];
    image->entry=be32(p+24);
    image->count=0;
    if (size!=32 || at>n || count>(n-at)/32 || image->entry>=SPU_LS) return E_NOEXEC;
    for (uint32_t i=0;i<count;i++) {
        const uint8_t *h=p+at+32*i;
        uint32_t type=be32(h),offset=be32(h+4),address=be32(h+8),file=be32(h+16),memory=be32(h+20);
        if (type!=1 && type!=4) return E_NOEXEC;
        if (offset>n || file>n-offset || image->count+2>SEGMENTS) return E_NOEXEC;
        if (type==4) { image->segment[image->count++]=(SpuSegment){SEG_INFO,0,32,offset+20}; continue; }
        if (memory<file || address>SPU_LS || memory>SPU_LS-address) return E_NOEXEC;
        if (file) image->segment[image->count++]=(SpuSegment){SEG_COPY,address,file,offset};
        if (memory>file) image->segment[image->count++]=(SpuSegment){SEG_FILL,address+file,memory-file,0};
    }
    return image->count?0:E_NOEXEC;
}
static uint32_t deploy(Ppu *c,Spu *spu,const SpuImage *image,const SpuImage *kernel) {
    for (unsigned i=0;i<image->count;i++) {
        const SpuSegment *g=image->segment+i;
        if (g->type==SEG_INFO) continue;
        if (g->ls>=SPU_LS || g->size>SPU_LS-g->ls) return E_INVAL;
        if (g->type==SEG_FILL) {
            uint8_t block[256];
            for (unsigned k=0;k<256;k++) block[k]=(uint8_t)(g->address>>(24-8*(k&3)));
            for (uint32_t k=0;k<g->size;k+=256) spu_ls_write(spu,g->ls+k,block,g->size-k<256?g->size-k:256);
            continue;
        }
        const uint8_t *from=kernel?g->address<=kernel->size && g->size<=kernel->size-g->address?kernel->data+g->address:NULL:ppu_at(c,g->address,g->size);
        if (!from) return E_FAULT;
        spu_ls_write(spu,g->ls,from,g->size);
    }
    return 0;
}
// Takes ownership of data. SPU programs may be wrapped in an unencrypted SELF.
static uint32_t image_create(Session *s,uint8_t *data,size_t size,SpuImage **out) {
    if (self_detect(data,size)) {
        uint8_t *elf=NULL; size_t n=0;
        SelfStatus rc=self_extract(data,size,&elf,&n);
        free(data);
        if (rc!=SELF_OK) return E_NOEXEC;
        data=elf; size=n;
    }
    unsigned i=0;
    while (i<IMAGES && s->spus->image[i]) ++i;
    SpuImage *image=i<IMAGES?calloc(1,sizeof *image):NULL;
    if (!image) { free(data); return E_AGAIN; }
    uint32_t rc=spu_elf(data,size,image);
    if (rc) { free(data); free(image); return rc; }
    image->data=data; image->size=size;
    image->id=0x22000000u+0x100*(++s->serial&0xffff);
    s->spus->image[i]=image;
    *out=image;
    return 0;
}
// Fills a private segment list from the guest's sys_spu_image_t.
static uint32_t image_read(Ppu *c,Session *s,uint64_t at,SpuImage *out,SpuImage **kernel) {
    if (!pointer(c,at,16,4)) return E_FAULT;
    uint32_t type=get32(c,at),entry=get32(c,at+4),list=get32(c,at+8);
    int32_t count=(int32_t)get32(c,at+12);
    *kernel=NULL;
    if (type==1) {
        SpuImage *k=find_image(s,entry);
        if (!k) return E_SRCH;
        *out=*k; *kernel=k;
        return 0;
    }
    if (type || entry>0x3fffc || count<=0 || count>SEGMENTS) return E_INVAL;
    if (!pointer(c,list,(uint32_t)count*24,4)) return E_FAULT;
    int copy=0;
    out->entry=entry; out->count=(unsigned)count;
    for (int i=0;i<count;i++) {
        uint32_t p=list+24*(uint32_t)i;
        SpuSegment g={get32(c,p),get32(c,p+4),get32(c,p+8),get32(c,p+12)};
        if (g.type!=SEG_INFO) {
            if ((g.type!=SEG_COPY && g.type!=SEG_FILL) || !g.size || (g.ls|g.size)&15 || g.ls>=SPU_LS || g.size>SPU_LS-g.ls) return E_INVAL;
            if (g.type==SEG_COPY && g.address&3) return E_INVAL;
            copy|=g.type==SEG_COPY;
        }
        out->segment[i]=g;
    }
    return copy?0:E_INVAL;
}
static void image_write(Ppu *c,uint32_t at,uint32_t type,uint32_t entry,uint32_t list,unsigned count) {
    ppu_write32(c,at,type); ppu_write32(c,at+4,entry); ppu_write32(c,at+8,list); ppu_write32(c,at+12,count);
}

// Group life cycle
static void group_finish(SpuGroup *g,uint32_t cause,uint32_t status) {
    Session *s=g->thread[0]->session;
    for (unsigned i=0;i<g->count;i++) if (g->thread[i]->spu->state==SPU_RUNNING) g->thread[i]->spu->state=SPU_STOPPED;
    g->state=G_INITIALIZED;
    g->running=0;
    g->suspended=g->waiting=0;
    g->cause=cause;
    g->status=status;
    if (g->waiter) {
        GuestThread *t=s->threads+g->waiter-1;
        if (t->output) ppu_write32(&t->cpu,t->output,cause);
        if (t->mode) ppu_write32(&t->cpu,t->mode,status);
        t->output=t->mode=0;
        g->waiter=0;
        g->cause=0;
        wake(t);
    }
}
#define DEFER(spu) do { if ((spu)->lane) { __atomic_store_n(&(spu)->deferred,1,__ATOMIC_RELEASE); return SPU_STALL; } } while (0)
static SpuStatus spu_service(Spu *spu,uint32_t code) {
    DEFER(spu);
    SpuThread *t=spu->user;
    Session *s=t->session;
    SpuGroup *g=t->group;
    if (code==0x100) { g->served=++s->spus->clock; return SPU_OK; } // yield
    if (!spu->out_full) { s->report->spu_error="SPU service without an outbound mailbox value"; return SPU_UNKNOWN; }
    switch (code) {
    case 0x101: // group exit
        spu->out_full=0;
        group_finish(g,JOIN_GROUP_EXIT,spu->out);
        return SPU_OK;
    case 0x102: // thread exit
        spu->out_full=0;
        t->exit_status=spu->out;
        t->exited=1;
        spu->state=SPU_STOPPED;
        if (!--g->running) group_finish(g,JOIN_ALL_EXIT,0);
        return SPU_OK;
    case 0x110: case 0x111: { // receive and tryreceive event
        EventQueue *q=NULL;
        if (spu->in_count) { spu->in[0]=E_BUSY; spu->in_count=1; spu->out_full=0; return SPU_OK; }
        for (unsigned i=0;i<SPU_QUEUES;i++) if (t->queue[i].queue && t->queue[i].number==spu->out) q=find_queue(s,t->queue[i].queue);
        if (q && !q->count && code==0x110) { g->waiting=(int)(t->id>>24)+1; return SPU_STALL; }
        g->waiting=0;
        spu->out_full=0;
        if (!q || !q->count) { spu_mail(spu,q?E_BUSY:E_INVAL); return SPU_OK; }
        QueueEvent *e=q->items+q->head;
        spu_mail(spu,0);
        for (unsigned i=1;i<4;i++) spu_mail(spu,(uint32_t)e->word[i]);
        q->head=(q->head+1)%q->capacity;
        --q->count;
        return SPU_OK;
    }
    default:
        s->report->spu_error="SPU stopped with an unknown service code";
        return SPU_UNKNOWN;
    }
}
// Outbound interrupt mailbox writes of managed threads are service requests.
static SpuStatus spu_request(Spu *spu,uint32_t value) {
    DEFER(spu);
    SpuThread *t=spu->user;
    Session *s=t->session;
    unsigned code=value>>24;
    if (!spu->out_full) { s->report->spu_error="SPU event without an outbound mailbox value"; return SPU_UNKNOWN; }
    uint32_t data=spu->out,rc=0;
    int answer=code<64 || code==128;
    if (answer && spu->in_count) { spu->in[0]=E_BUSY; spu->in_count=1; spu->out_full=0; return SPU_OK; }
    if (code<128) {
        unsigned port=code&63;
        QueueEvent e={{SPU_EVENT_USER,t->id,(uint64_t)port<<32|(value&0xffffff),data}};
        rc=!find_queue(s,t->port[port])?E_NOTCONN:queue_send(s,t->port[port],&e)?0:E_BUSY;
    } else if (code==128 || code==192) {
        if ((value&0xffffff)>63) return SPU_INVALID;
        rc=flag_set(s,data,UINT64_C(1)<<(value&63));
    } else { s->report->spu_error="unknown SPU interrupt mailbox request"; return SPU_UNKNOWN; }
    spu->out_full=0;
    if (answer) spu_mail(spu,rc);
    return SPU_OK;
}
// Local stores and signal registers of other SPUs, as seen through the MFC.
static int remote_access(Spu *spu,Spu *to,uint32_t off,uint32_t size,uint32_t lsa,int put);
static int spu_remote(Spu *spu,uint64_t address,uint32_t size,uint32_t lsa,int put) {
    Session *s=spu->memory.user;
    uint32_t ea=(uint32_t)address,off=ea&0xfffff;
    unsigned slot=(ea>>20)&15;
    Spu *to=NULL;
    if (ea>>28==0xe && slot<s->limit) to=s->raw[slot];
    if (ea>>28==0xf && spu->user) {
        SpuGroup *g=((SpuThread*)spu->user)->group;
        if (slot<g->count) to=g->thread[slot]->spu;
    }
    if (!to) return 0;
    if (!spu->lane) return remote_access(spu,to,off,size,lsa,put);
    // Two SPUs may address each other, so a worker never waits for the second lock.
    if (!host_try(spu_lock(to),spu->lane)) return -1;
    int done=remote_access(spu,to,off,size,lsa,put);
    host_unlock(spu_lock(to));
    return done;
}
static int remote_access(Spu *spu,Spu *to,uint32_t off,uint32_t size,uint32_t lsa,int put) {
    if (off+size<=SPU_LS) {
        uint8_t block[16384];
        spu_ls_read(put?spu:to,put?lsa:off,block,size);
        spu_ls_write(put?to:spu,put?off:lsa,block,size);
        return 1;
    }
    uint32_t v;
    uint8_t b[4];
    if (size!=4) return 0;
    if (put) { spu_ls_read(spu,lsa,b,4); v=be32(b); return raw_word(to,off,1,&v)==SPU_OK; }
    if (raw_word(to,off,0,&v)) return 0;
    for (unsigned i=0;i<4;i++) b[i]=(uint8_t)(v>>(24-8*i));
    spu_ls_write(spu,lsa,b,4);
    return 1;
}
static uint64_t spu_timebase(Spu *spu) {
    Session *s=spu->memory.user;
    Ppu c={.user=s};
    if (!spu->lane || s->clock) return guest_timebase(&c);
    uint64_t now=__atomic_load_n(&s->shared_time,__ATOMIC_RELAXED); // virtual time belongs to the emulation thread
    return now/10*798+now%10*798/10;
}
static const SpuHooks managed_hooks={spu_service,spu_request,spu_remote,spu_timebase};
static const SpuHooks raw_hooks={NULL,NULL,spu_remote,spu_timebase};
static Spu *new_spu(Session *s,const SpuHooks *hooks) {
    Spu *spu=spu_create(NULL,0,s->map,&s->report->spu);
    if (!spu) return NULL;
    if (!s->spu_jit && !(s->io && s->io->spu_interpreter)) s->spu_jit=spu_jit_create();
    spu->cache=spu_cache_create(s->spu_jit);
    crew_start(s);
    if (s->crew) { spu->shared=1; spu->stats=&spu->own; crew_merge(s,spu); spu->full=&s->crew->code_full; }
    spu->memory.user=s;
    spu->hooks=hooks;
    return spu;
}
static void free_spu(Spu *spu) { if (spu) { Session *s=spu->memory.user; if (s->crew) { s->crew->count=0; crew_merge(s,spu); } spu_cache_destroy(spu->cache); spu_destroy(spu); } }
static void free_group(SpuGroup *g) {
    for (unsigned i=0;i<g->count;i++) { free_spu(g->thread[i]->spu); free(g->thread[i]); }
    free(g);
}
static void spu_release(Session *s) {
    crew_stop(s);
    spurs_release(s);
    for (unsigned i=0;i<5;i++) free_spu(s->raw[i]);
    if (s->spus) {
        for (unsigned i=0;i<GROUPS;i++) if (s->spus->group[i]) free_group(s->spus->group[i]);
        for (unsigned i=0;i<IMAGES;i++) if (s->spus->image[i]) { free(s->spus->image[i]->data); free(s->spus->image[i]); }
        free(s->spus);
    }
    spu_jit_destroy(s->spu_jit);
}
static uint32_t start_group(Ppu *c,Session *s,SpuGroup *g) {
    if (g->state!=G_INITIALIZED) return E_STAT;
    for (unsigned i=0;i<g->count;i++) {
        SpuThread *t=g->thread[i];
        Spu *spu=t->spu;
        // A fresh context: LV2 clears the registers and the local store.
        Spu keep=*spu;
        memset(spu,0,offsetof(Spu,memory));
        spu->ls=keep.ls;
        memcpy(spu->version,keep.version,sizeof spu->version);
        memcpy(spu->code,keep.code,sizeof spu->code);
        memset(spu->ls,0,SPU_LS);
        spu_touch(spu,0,SPU_LS);
        spu->signal_or=keep.signal_or;
        SpuImage *kernel=t->image.id?find_image(s,t->image.id):NULL;
        if (t->image.id && !kernel) return E_SRCH;
        uint32_t rc=deploy(c,spu,&t->image,kernel);
        if (rc) return rc;
        for (unsigned k=0;k<4;k++) { spu->r[3+k][0]=(uint32_t)(t->argument[k]>>32); spu->r[3+k][1]=(uint32_t)t->argument[k]; }
        spu->r[1][0]=0x3fff0;
        spu->pc=t->image.entry&SPU_MASK;
        spu->state=SPU_RUNNING;
        spu->deferred=spu->fault=spu->passes=0;
        t->exited=0;
        t->exit_status=0;
    }
    g->running=g->count;
    g->state=G_RUNNING;
    g->cause=0;
    g->suspended=g->waiting=0;
    ++s->report->spu_groups;
    if (g->run_queue) { QueueEvent e={{SPU_EVENT_RUN,g->id,0,0}}; queue_send(s,g->run_queue,&e); }
    return 0;
}
static int spu_live(Session *s) {
    if (spurs_live(s) || spurs_ready(s)) return 1;
    for (unsigned i=0;i<s->limit;i++) if (raw_running(s->raw[i])) return 1;
    for (unsigned i=0;s->spus && i<GROUPS;i++) if (s->spus->group[i] && s->spus->group[i]->state==G_RUNNING) return 1;
    return 0;
}
// Gives every scheduled SPU one slice. Groups are gang scheduled by priority on
// the SPUs that RawSPUs leave free, and equal priorities take turns.
static PpuStatus crew_slice(Session *,int *);
static PpuStatus spu_slice(Session *s,unsigned budget,int *progress) {
    if (s->crew) return crew_slice(s,progress);
    SpuStats *stats=&s->report->spu;
    uint64_t before=stats->steps;
    uint32_t stored=stats->put_bytes;
    unsigned room=USABLE_SPUS;
    SpuStatus rc=SPU_OK;
    for (unsigned i=0;i<s->limit;i++) if (s->raw[i]) {
        --room;
        if (raw_running(s->raw[i]) && (rc=raw_tick(s->raw[i],budget))) return result(rc);
    }
    PpuStatus tasks=spurs_slice(s,budget,&room);
    if (tasks) return tasks;
    int tried[GROUPS]={0};
    for (;s->spus;) {
        int pick=-1;
        for (int i=0;i<GROUPS;i++) {
            SpuGroup *g=s->spus->group[i],*p=pick<0?NULL:s->spus->group[pick];
            if (!g || tried[i] || g->state!=G_RUNNING || g->suspended) continue;
            if (!p || g->priority<p->priority || (g->priority==p->priority && g->served<p->served)) pick=i;
        }
        if (pick<0) break;
        tried[pick]=1;
        SpuGroup *g=s->spus->group[pick];
        if (g->running>room) continue;
        uint64_t start=stats->steps;
        for (unsigned i=0;i<g->count && g->state==G_RUNNING;i++) {
            Spu *spu=g->thread[i]->spu;
            if (spu->state!=SPU_RUNNING || (g->waiting && g->waiting!=(int)i+1)) continue;
            s->report->spu_thread=g->thread[i]->id;
            rc=spu_run(spu,budget);
            if (spu->state==SPU_HALT) { s->report->spu_error="SPU halt instruction"; rc=SPU_UNKNOWN; }
            if (rc) { spu_blame(s,rc); s->report->spu_last=*stats; memcpy(s->report->spu_registers,spu->r,sizeof spu->r); return result(rc); }
        }
        if (stats->steps!=start) { room-=g->count<room?g->count:room; g->served=++s->spus->clock; }
    }
    if (stats->put_bytes!=stored) s->threads[s->current].cpu.reserved_bytes=0; // others lost theirs when switched out
    *progress=stats->steps!=before;
    return PPU_OK;
}
// The workers may just not have had a turn on the host. Before a deadlock is reported every SPU gets one here.
static int crew_probe(Session *s) {
    if (!s->crew) return 0;
    crew_hold(s);
    int moved=0;
    for (unsigned i=0;i<s->crew->count;i++) {
        Spu *spu=s->crew->run[i];
        uint64_t before=spu->own.steps;
        if (spu->deferred) continue; // its service was just tried
        if (spu->state!=SPU_RUNNING) continue;
        SpuStatus rc=spu_run(spu,64);
        if (rc) spu->fault=(uint32_t)rc;
        if (rc || spu->own.steps!=before) moved=1;
        if (rc) spu->deferred=1;
    }
    if (moved) { s->crew->calm=0; crew_alert(s->crew); }
    crew_release(s);
    return moved;
}
static uint64_t spu_next_event(Session *s) { // microseconds until a decrementer event, or UINT64_MAX
    uint64_t first=UINT64_MAX,now=0;
    for (unsigned i=0;s->spus && i<GROUPS;i++) if (s->spus->group[i] && s->spus->group[i]->state==G_RUNNING)
        for (unsigned k=0;k<s->spus->group[i]->count;k++) {
            Spu *spu=s->spus->group[i]->thread[k]->spu;
            uint64_t t=spu_wake_time(spu);
            now=spu_timebase(spu);
            if (spu->state==SPU_RUNNING && t<first) first=t;
        }
    return first==UINT64_MAX?first:first<=now?1:(first-now)*10/798+1;
}

static PpuStatus group_call(Ppu *c,Session *s,SpuGroup *g) {
    uint64_t *r=c->gpr,b=r[4];
    switch (r[11]) {
    case 171: // destroy
        if (g->state==G_RUNNING) return reply(c,E_BUSY);
        for (unsigned i=0;i<GROUPS;i++) if (s->spus->group[i]==g) s->spus->group[i]=NULL;
        free_group(g);
        return reply(c,0);
    case 173: return reply(c,start_group(c,s,g));
    case 174: case 175:
        if (g->state!=G_RUNNING) return reply(c,E_STAT);
        g->suspended=r[11]==174;
        return reply(c,0);
    case 176: return reply(c,g->state==G_RUNNING?0:E_STAT);
    case 177: // terminate
        if (g->state!=G_RUNNING || g->waiting) return reply(c,E_STAT);
        group_finish(g,JOIN_TERMINATED,(uint32_t)b);
        return reply(c,0);
    case 178: { // join
        if (g->state==G_CREATED) return reply(c,E_STAT);
        if (g->waiter) return reply(c,E_BUSY);
        if ((b && !pointer(c,b,4,4)) || (r[5] && !pointer(c,r[5],4,4))) return PPU_BAD_ADDRESS;
        GuestThread *self=s->threads+s->current;
        reply(c,b && r[5]?0:E_FAULT);
        if (g->cause && g->state==G_INITIALIZED) {
            if (b) ppu_write32(c,b,g->cause);
            if (r[5]) ppu_write32(c,r[5],g->status);
            g->cause=0;
            return PPU_OK;
        }
        g->waiter=s->current+1;
        self->output=(uint32_t)b;
        self->mode=(uint32_t)r[5];
        park(s,self,g->id,0);
        return PPU_OK;
    }
    case 179:
        if ((int32_t)b<16 || (int32_t)b>255) return reply(c,E_INVAL);
        g->priority=(int32_t)b;
        return reply(c,0);
    case 180:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,b,(uint32_t)g->priority);
        return reply(c,0);
    case 185: case 186: {
        uint32_t *to=r[r[11]==185?5:4]==1?&g->run_queue:r[r[11]==185?5:4]==2?&g->exception_queue:NULL;
        if (r[11]==186) { if (to) *to=0; return reply(c,0); }
        if (!to) return reply(c,E_INVAL);
        if (find_queue(s,*to)) return reply(c,E_BUSY);
        if (!find_queue(s,(uint32_t)b)) return reply(c,E_SRCH);
        *to=(uint32_t)b;
        return reply(c,0);
    }
    case 251: { // connect one free port on every thread
        if (!r[5]) return reply(c,E_INVAL);
        if (!find_queue(s,(uint32_t)b)) return reply(c,E_SRCH);
        if (g->state==G_CREATED) return reply(c,E_STAT);
        if (!pointer(c,r[6],1,1)) return PPU_BAD_ADDRESS;
        for (unsigned p=0;p<SPU_PORTS;p++) if (r[5]>>p&1) {
            int used=0;
            for (unsigned i=0;i<g->count;i++) used|=find_queue(s,g->thread[i]->port[p])!=NULL;
            if (used) continue;
            for (unsigned i=0;i<g->count;i++) g->thread[i]->port[p]=(uint32_t)b;
            uint8_t v=(uint8_t)p;
            memcpy(ppu_at(c,r[6],1),&v,1);
            ppu_dirty(c,r[6],1);
            return reply(c,0);
        }
        return reply(c,E_ISCONN);
    }
    case 252:
        if (b>63) return reply(c,E_INVAL);
        for (unsigned i=0;i<g->count;i++) g->thread[i]->port[b]=0;
        return reply(c,0);
    default: return PPU_UNSUPPORTED;
    }
}
static PpuStatus spu_thread_call(Ppu *c,Session *s,SpuThread *t) {
    uint64_t *r=c->gpr,b=r[4];
    Spu *spu=t->spu;
    switch (r[11]) {
    case 165:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        if (!t->exited) return reply(c,E_STAT);
        ppu_write32(c,b,t->exit_status);
        return reply(c,0);
    case 166:
        if (!pointer(c,b,32,8)) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<4;i++) t->argument[i]=(uint64_t)get32(c,b+8*i)<<32|get32(c,b+8*i+4);
        return reply(c,0);
    case 181: case 182: {
        uint32_t type=(uint32_t)r[6],lsa=(uint32_t)b;
        uint8_t d[8];
        if (lsa>=SPU_LS || type>8 || !type || ((type|lsa)&(type-1))) return reply(c,E_INVAL);
        if (t->group->state!=G_RUNNING) return reply(c,E_STAT);
        if (r[11]==181) {
            for (unsigned i=0;i<type;i++) d[i]=(uint8_t)(r[5]>>(8*(type-1-i)));
            spu_ls_write(spu,lsa,d,type);
            return reply(c,0);
        }
        if (!pointer(c,r[5],8,8)) return PPU_BAD_ADDRESS;
        spu_ls_read(spu,lsa,d,type);
        uint64_t v=0;
        for (unsigned i=0;i<type;i++) v=v<<8|d[i];
        put64(c,(uint32_t)r[5],v);
        return reply(c,0);
    }
    case 184:
        if (b>1) return reply(c,E_INVAL);
        spu_signal(spu,(unsigned)b,(uint32_t)r[5]);
        return reply(c,0);
    case 187:
        if (b>3) return reply(c,E_INVAL);
        spu->signal_or=(uint32_t)b;
        return reply(c,0);
    case 188:
        if (!pointer(c,b,8,8)) return PPU_BAD_ADDRESS;
        put64(c,(uint32_t)b,spu->signal_or);
        return reply(c,0);
    case 190: // a full mailbox loses its newest entry, as on the hardware
        if (!spu_mail(spu,(uint32_t)b)) spu->in[3]=(uint32_t)b;
        return reply(c,0);
    case 191:
        if (!find_queue(s,(uint32_t)b)) return reply(c,E_SRCH);
        if (r[5]!=1 || r[6]>63) return reply(c,E_INVAL);
        if (find_queue(s,t->port[r[6]])) return reply(c,E_ISCONN);
        t->port[r[6]]=(uint32_t)b;
        return reply(c,0);
    case 192:
        if (b!=1 || r[5]>63) return reply(c,E_INVAL);
        if (!find_queue(s,t->port[r[5]])) return reply(c,E_NOTCONN);
        t->port[r[5]]=0;
        return reply(c,0);
    case 193: {
        EventQueue *q=find_queue(s,(uint32_t)b);
        if (!q) return reply(c,E_SRCH);
        if (q->type!=2) return reply(c,E_INVAL);
        int at=-1;
        for (int i=SPU_QUEUES-1;i>=0;i--) {
            if (!find_queue(s,t->queue[i].queue)) at=i;
            else if (t->queue[i].number==(uint32_t)r[5] || t->queue[i].queue==(uint32_t)b) return reply(c,E_BUSY);
        }
        if (at<0) return reply(c,E_AGAIN);
        t->queue[at].number=(uint32_t)r[5];
        t->queue[at].queue=(uint32_t)b;
        return reply(c,0);
    }
    case 194:
        for (unsigned i=0;i<SPU_QUEUES;i++) if (t->queue[i].queue && t->queue[i].number==(uint32_t)b) { t->queue[i].queue=0; return reply(c,0); }
        return reply(c,E_SRCH);
    default: return PPU_UNSUPPORTED;
    }
}
static PpuStatus create_group(Ppu *c,Session *s) {
    uint64_t *r=c->gpr;
    if (!pointer(c,r[3],4,4) || !pointer(c,r[6],12,4)) return PPU_BAD_ADDRESS;
    uint32_t n=(uint32_t)r[4],length=get32(c,r[6]),name=get32(c,r[6]+4),type=get32(c,r[6]+8);
    int32_t priority=(int32_t)r[5];
    if (length>0x80 || !n || n>USABLE_SPUS) return reply(c,E_INVAL);
    if (type!=0 && type!=4 && type!=0x18 && type!=0x20 && type!=0x24) return reply(c,E_INVAL);
    if (type<0x18 && (priority<16 || priority>255)) return reply(c,E_INVAL);
    unsigned i=0;
    while (i<GROUPS && s->spus->group[i]) ++i;
    if (i==GROUPS) return reply(c,E_AGAIN);
    SpuGroup *g=calloc(1,sizeof *g);
    if (!g) return reply(c,E_NOMEM);
    g->id=0x04000000u+0x100*(++s->spus->groups_made);
    g->type=type;
    g->priority=type<0x18?priority:15;
    g->size=n;
    memset(g->map,-1,sizeof g->map);
    const uint8_t *text=length?ppu_at(c,name,length):NULL;
    if (text) snprintf(g->name,sizeof g->name,"%.*s",(int)(length<31?length:31),(const char*)text);
    s->spus->group[i]=g;
    ppu_write32(c,r[3],g->id);
    return reply(c,0);
}
static PpuStatus create_spu_thread(Ppu *c,Session *s) {
    uint64_t *r=c->gpr; // thread, group, number, image, attributes, arguments
    SpuGroup *g=find_group(s,(uint32_t)r[4]);
    if (r[5]>255) return reply(c,E_INVAL);
    if (!pointer(c,r[3],4,4) || !pointer(c,r[7],12,4) || !pointer(c,r[8],32,8)) return PPU_BAD_ADDRESS;
    if (get32(c,r[7]+4)>0x80 || get32(c,r[7]+8)&~3u) return reply(c,E_INVAL);
    if (!g) return reply(c,E_SRCH);
    if (g->state!=G_CREATED || g->map[r[5]]>=0) return reply(c,E_BUSY);
    SpuThread *t=calloc(1,sizeof *t);
    SpuImage *kernel;
    if (!t) return reply(c,E_NOMEM);
    uint32_t rc=image_read(c,s,r[6],&t->image,&kernel);
    if (rc) { free(t); return reply(c,rc); }
    t->image.id=kernel?kernel->id:0;
    t->session=s;
    t->group=g;
    t->number=(uint32_t)r[5];
    t->id=g->count<<24|(g->id&0xffffff);
    for (unsigned i=0;i<4;i++) t->argument[i]=(uint64_t)get32(c,r[8]+8*i)<<32|get32(c,r[8]+8*i+4);
    t->spu=new_spu(s,&managed_hooks);
    if (!t->spu) { free(t); return reply(c,E_NOMEM); }
    t->spu->user=t;
    t->spu->index=g->count;
    g->map[t->number]=(int8_t)g->count;
    g->thread[g->count++]=t;
    if (g->count==g->size) g->state=G_INITIALIZED;
    ++s->report->spu_threads;
    ppu_write32(c,r[3],t->id);
    return reply(c,0);
}
static PpuStatus image_call(Ppu *c,Session *s) {
    uint64_t *r=c->gpr;
    uint32_t out=(uint32_t)r[3],source=(uint32_t)r[4];
    if (!pointer(c,out,16,4)) return PPU_BAD_ADDRESS;
    SpuImage *k=get32(c,out)==1?find_image(s,get32(c,out+4)):NULL;
    switch (r[11]) {
    case 156: { // open from the file system
        const char *path=(const char*)ppu_at(c,source,1);
        uint8_t *data; size_t size;
        char name[256];
        if (!path) return PPU_BAD_ADDRESS;
        unsigned n=0;
        const uint8_t *p;
        while (n<255 && (p=ppu_at(c,source+n,1)) && *p) name[n++]=(char)*p;
        name[n]=0;
        if (!vfs_load(&s->fs,name,&data,&size)) return reply(c,E_NOENT);
        uint32_t rc=image_create(s,data,size,&k);
        if (rc) return reply(c,rc);
        image_write(c,out,1,k->id,0,k->count);
        return reply(c,0);
    }
    case 157: { // import from memory
        size_t size=(uint32_t)r[5];
        const uint8_t *p=ppu_at(c,source,size);
        if (!p || !size) return PPU_BAD_ADDRESS;
        uint8_t *data=malloc(size);
        if (!data) return reply(c,E_NOMEM);
        memcpy(data,p,size);
        uint32_t rc=image_create(s,data,size,&k);
        if (rc) return reply(c,rc);
        image_write(c,out,1,k->id,0,k->count);
        return reply(c,0);
    }
    case 155: // entry and segment count
        if (!k) return reply(c,E_SRCH);
        if (!pointer(c,source,4,4) || !pointer(c,r[5],4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,source,k->entry);
        ppu_write32(c,r[5],k->count);
        return reply(c,0);
    case 158:
        if (get32(c,out)!=1) return reply(c,E_INVAL);
        if (!k) return reply(c,E_SRCH);
        for (unsigned i=0;i<IMAGES;i++) if (s->spus->image[i]==k) s->spus->image[i]=NULL;
        free(k->data);
        free(k);
        return reply(c,0);
    default: return PPU_UNSUPPORTED;
    }
}
static PpuStatus spu_call(Ppu *c,Session *s) {
    uint64_t *r=c->gpr;
    unsigned id=(unsigned)r[11];
    expire_waits(s);
    if (!s->spus && !(s->spus=calloc(1,sizeof *s->spus))) return reply(c,E_NOMEM);
    switch (id) {
    case 169:
        if (r[3]>6 || r[4]>5) return reply(c,E_INVAL);
        if (s->active) return reply(c,E_BUSY);
        s->limit=(unsigned)r[4];
        s->initialized=1;
        return reply(c,0);
    case 160: {
        if (!s->initialized || r[4]) return PPU_UNSUPPORTED;
        if (!pointer(c,r[3],4,4)) return PPU_BAD_ADDRESS;
        unsigned slot=0;
        while (slot<s->limit && s->raw[slot]) ++slot;
        if (slot==s->limit) return reply(c,E_AGAIN);
        s->raw[slot]=new_spu(s,&raw_hooks);
        if (!s->raw[slot]) return reply(c,E_NOMEM);
        ++s->active;
        ppu_write32(c,r[3],slot);
        return reply(c,0);
    }
    case 161: case 163: case 196: case 197: {
        if (r[3]>=s->limit || !s->raw[r[3]]) return reply(c,E_SRCH);
        Spu *spu=s->raw[r[3]];
        if (id==161) { free_spu(spu); s->raw[r[3]]=NULL; --s->active; return reply(c,0); }
        if (id==196) { if (r[4]>3) return reply(c,E_INVAL); spu->signal_or=(uint32_t)r[4]; return reply(c,0); }
        if (!pointer(c,r[4],4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,r[4],id==163?spu->intr:spu->signal_or);
        if (id==163) spu->intr_full=0;
        return reply(c,0);
    }
    case 155: case 156: case 157: case 158: return image_call(c,s);
    case 170: return create_group(c,s);
    case 172: return create_spu_thread(c,s);
    case 171: case 173: case 174: case 175: case 176: case 177: case 178: case 179: case 180: case 185: case 186: case 251: case 252: {
        SpuGroup *g=find_group(s,(uint32_t)r[3]);
        return g?group_call(c,s,g):reply(c,E_SRCH);
    }
    case 165: case 166: case 181: case 182: case 184: case 187: case 188: case 190: case 191: case 192: case 193: case 194: {
        SpuThread *t=find_spu(s,(uint32_t)r[3]);
        return t?spu_thread_call(c,s,t):reply(c,E_SRCH);
    }
    default: return PPU_UNSUPPORTED; // RawSPU interrupt tags
    }
}
// Runtime library wrappers. Direct images keep their segment list in guest memory.
static PpuStatus spu_library(Ppu *c,Session *s) {
    uint64_t *r=c->gpr;
    unsigned id=(unsigned)r[11];
    if (!s->spus && !(s->spus=calloc(1,sizeof *s->spus))) return reply(c,E_NOMEM);
    if (id==H_SYS_SPU_IMAGE_CLOSE) {
        if (!pointer(c,r[3],16,4)) return PPU_BAD_ADDRESS;
        if (get32(c,r[3])==1) { r[11]=158; return image_call(c,s); }
        if (get32(c,r[3])) return reply(c,E_INVAL);
        return reply(c,heap_free(s,get32(c,r[3]+8))?0:E_INVAL);
    }
    if (id==H_SYS_SPU_IMAGE_IMPORT) { // image, source, type
        if (!pointer(c,r[3],16,4)) return PPU_BAD_ADDRESS;
        uint32_t source=(uint32_t)r[4],size=52;
        const uint8_t *h=ppu_at(c,source,52);
        if (!h) return PPU_BAD_ADDRESS;
        if (memcmp(h,"\177ELF",4)) return reply(c,E_NOEXEC); // SELF wrapped images go through sys_spu_image_open
        uint32_t table=be32(h+28),count=(uint32_t)h[44]<<8|h[45];
        if (count>SEGMENTS || table>0x1000000) return reply(c,E_NOEXEC);
        for (uint32_t i=0;i<count;i++) {
            const uint8_t *p=ppu_at(c,(uint64_t)source+table+32*i,32);
            if (!p) return PPU_BAD_ADDRESS;
            uint32_t end=be32(p+4)+be32(p+16);
            if (end>0x1000000) return reply(c,E_NOEXEC);
            if (end>size) size=end;
            if (table+32*i+32>size) size=table+32*i+32;
        }
        if (!r[5]) { r[5]=size; r[11]=157; return image_call(c,s); }
        const uint8_t *file=ppu_at(c,source,size);
        SpuImage image;
        if (!file) return PPU_BAD_ADDRESS;
        uint32_t rc=spu_elf(file,size,&image);
        if (rc) return reply(c,rc);
        uint32_t list=heap_alloc(s,image.count*24,16);
        if (!list) return reply(c,E_NOMEM);
        for (unsigned i=0;i<image.count;i++) {
            const SpuSegment *g=image.segment+i;
            uint32_t at=list+24*i;
            ppu_write32(c,at,g->type); ppu_write32(c,at+4,g->ls); ppu_write32(c,at+8,g->size);
            ppu_write32(c,at+12,g->type==SEG_FILL?0:g->address+source); put64(c,at+16,0);
        }
        image_write(c,(uint32_t)r[3],0,image.entry,list,image.count);
        return reply(c,0);
    }
    if (r[3]>=s->limit || !s->raw[r[3]]) return reply(c,E_SRCH);
    SpuImage image,*kernel=NULL;
    uint32_t rc;
    if (id==H_SYS_RAW_SPU_IMAGE_LOAD) rc=image_read(c,s,r[4],&image,&kernel);
    else {
        char name[256]; unsigned n=0; const uint8_t *p; uint8_t *data; size_t size;
        while (n<255 && (p=ppu_at(c,r[4]+n,1)) && *p) name[n++]=(char)*p;
        name[n]=0;
        if (!pointer(c,r[5],4,4)) return PPU_BAD_ADDRESS;
        if (!vfs_load(&s->fs,name,&data,&size)) return reply(c,E_NOENT);
        rc=image_create(s,data,size,&kernel);
        if (!rc) { image=*kernel; ppu_write32(c,r[5],image.entry); }
    }
    if (!rc) rc=deploy(c,s->raw[r[3]],&image,kernel);
    if (!rc && id==H_SYS_RAW_SPU_IMAGE_LOAD) s->raw[r[3]]->pc=image.entry&~3u; // it also sets the program counter
    return reply(c,rc);
}
