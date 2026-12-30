// SPDX-License-Identifier: GPL-2.0-only
// SPURS: tasksets, tasks, signals and event flags on emulated SPUs.
// Structure layouts and the taskset state machine follow RPCS3's cellSpurs.h and
// cellSpursSpu.cpp. The policy module runs on the host: each SPU of an instance
// executes real task programs, and reaches the host through the module's system
// call address in its local store.
enum { SPURS=4, SPURS_SYSCALL=0xa70, TASKSET_CONTEXT=0x2700, TASK_TOP=0x3000, SPURS_STOP=0x3ff0 };
enum { TS_RUNNING=0, TS_READY=0x10, TS_PENDING=0x20, TS_ENABLED=0x30, TS_SIGNALLED=0x40, TS_WAITING=0x50, TS_SPURS=0x60, TS_ARGS=0x68, TS_CLEAR_LS=0x70, TS_FLAG_TASK=0x72, TS_LAST=0x73, TS_WID=0x74, TS_INFO=0x80, TS_BYTES=6400 };
enum { WS_STATE=0x80, WS_STATUS=0x90, WS_ENABLED=0xb0, WS_INFO=0xb00 }; // workloads 0 to 15 of a CellSpurs
enum { TASK_AGAIN=0x80410901u, TASK_INVAL, TASK_NOSYS, TASK_NOMEM, TASK_SRCH, TASK_NOEXEC=0x80410907u, TASK_PERM=0x80410909u, TASK_BUSY, TASK_STAT=0x8041090fu, TASK_ALIGN, TASK_NULL };
typedef struct { Spu *spu; struct Spurs *owner; uint32_t taskset,wid,thread; unsigned task; int active; } SpursSpu;
typedef struct Spurs { Session *session; uint32_t address,group; unsigned count; SpursSpu spu[8]; uint32_t port[SPU_PORTS]; uint64_t served; struct { uint32_t next,size,left; } job[16]; } Spurs;

static unsigned ts8(Ppu *c,uint32_t a) { const uint8_t *p=ppu_at(c,a,1); return p?*p:0; }
static void set8(Ppu *c,uint32_t a,unsigned v) { uint8_t *p=ppu_at(c,a,1); if (p) { *p=(uint8_t)v; ppu_dirty(c,a,1); } }
static int task_bit(Ppu *c,uint32_t set,unsigned which,unsigned task) { return get32(c,set+which+4*(task/32))>>(31-task%32)&1; }
static void set_bit(Ppu *c,uint32_t set,unsigned which,unsigned task,int on) {
    uint32_t at=set+which+4*(task/32),v=get32(c,at),bit=1u<<(31-task%32);
    ppu_write32(c,at,on?v|bit:v&~bit);
}
static Ppu *spurs_cpu(Session *s) { return &s->threads[s->current].cpu; }
static Spurs *find_spurs(Session *s,uint64_t address) {
    for (unsigned i=0;i<SPURS;i++) if (s->spurs[i] && s->spurs[i]->address==(uint32_t)address) return s->spurs[i];
    return NULL;
}
enum { ASK_POLL_SIGNAL, ASK_DESTROY, ASK_YIELD, ASK_WAIT, ASK_POLL, ASK_SELECT, ASK_WAIT_FLAG };
// One transition of the taskset, as the policy module does under a reservation.
static int taskset_request(Ppu *c,uint32_t set,int ask,unsigned task,unsigned *selected,int *resumed) {
    uint32_t running[4],ready[4],enabled[4],signalled[4],waiting[4];
    int rc=0;
    unsigned w=task/32&3,flag=ts8(c,set+TS_FLAG_TASK);
    uint32_t bit=1u<<(31-task%32);
    for (unsigned i=0;i<4;i++) {
        uint32_t r=get32(c,set+TS_READY+4*i)|get32(c,set+TS_PENDING+4*i),g=get32(c,set+TS_SIGNALLED+4*i);
        running[i]=get32(c,set+TS_RUNNING+4*i); enabled[i]=get32(c,set+TS_ENABLED+4*i); waiting[i]=get32(c,set+TS_WAITING+4*i);
        if (running[i]&waiting[i] || (running[i]|r|g|waiting[i])&~enabled[i]) return -1;
        signalled[i]=g&r; ready[i]=g|r;
    }
    switch (ask) {
    case ASK_POLL_SIGNAL: rc=(signalled[w]&bit)!=0; signalled[w]&=~bit; break;
    case ASK_DESTROY: running[w]&=~bit; enabled[w]&=~bit; signalled[w]&=~bit; ready[w]&=~bit; break;
    case ASK_YIELD: running[w]&=~bit; waiting[w]|=bit; break;
    case ASK_WAIT: if (!(signalled[w]&bit)) { running[w]&=~bit; waiting[w]|=bit; ready[w]&=~bit; } else rc=1; break;
    case ASK_WAIT_FLAG:
        if (flag==0x81) set8(c,set+TS_FLAG_TASK,0x80);
        else if (flag==0x80) { set8(c,set+TS_FLAG_TASK,task); running[w]&=~bit; waiting[w]|=bit; rc=1; }
        else rc=(int)TASK_BUSY;
        break;
    case ASK_POLL: case ASK_SELECT: {
        unsigned last=ts8(c,set+TS_LAST),pick=128;
        for (unsigned k=1;k<=128 && pick==128;k++) {
            unsigned t=(last+k)&127;
            if ((ready[t/32]&~running[t/32])>>(31-t%32)&1 && t!=flag) pick=t;
        }
        rc=pick<128;
        if (ask==ASK_POLL) break;
        *selected=pick;
        if (pick<128) {
            uint32_t b=1u<<(31-pick%32);
            *resumed=(waiting[pick/32]&b)!=0;
            running[pick/32]|=b; waiting[pick/32]&=~b;
            set8(c,set+TS_LAST,pick);
        }
    }
    }
    for (unsigned i=0;i<4;i++) {
        ppu_write32(c,set+TS_RUNNING+4*i,running[i]); ppu_write32(c,set+TS_READY+4*i,ready[i]); ppu_write32(c,set+TS_PENDING+4*i,0);
        ppu_write32(c,set+TS_ENABLED+4*i,enabled[i]); ppu_write32(c,set+TS_SIGNALLED+4*i,signalled[i]); ppu_write32(c,set+TS_WAITING+4*i,waiting[i]);
    }
    return rc;
}
static void ls32(Spu *spu,uint32_t at,uint32_t v) { uint8_t b[4]={(uint8_t)(v>>24),(uint8_t)(v>>16),(uint8_t)(v>>8),(uint8_t)v}; spu_ls_write(spu,at,b,4); }
static uint32_t load_task(Ppu *c,Spu *spu,uint32_t elf,int read_only,uint32_t *entry,uint32_t *lowest) {
    const uint8_t *h=ppu_at(c,elf,52);
    if (!h || memcmp(h,"\177ELF\1\2",6) || (h[18]<<8|h[19])!=23) return TASK_NOEXEC;
    uint32_t table=be32(h+28),count=(uint32_t)h[44]<<8|h[45];
    *entry=be32(h+24); *lowest=SPU_LS;
    for (uint32_t i=0;i<count && i<32;i++) {
        const uint8_t *p=ppu_at(c,(uint64_t)elf+table+32*i,32);
        if (!p) return TASK_NOEXEC;
        uint32_t offset=be32(p+4),at=be32(p+8),file=be32(p+16),memory=be32(p+20),flags=be32(p+24);
        if (be32(p)!=1) continue;
        if (at<TASK_TOP || at>SPU_LS || memory>SPU_LS-at || file>memory) return TASK_NOEXEC;
        if (at<*lowest) *lowest=at;
        if (read_only && flags&2) continue;
        const uint8_t *data=file?ppu_at(c,(uint64_t)elf+offset,file):NULL;
        if (file && !data) return TASK_NOEXEC;
        if (file) spu_ls_write(spu,at,data,file);
    }
    return *entry<SPU_LS?0:TASK_NOEXEC;
}
static void clear_ls(Spu *spu,uint32_t from) { memset((uint8_t*)spu->ls+from,0,SPU_LS-from); spu_touch(spu,from,SPU_LS-from); }
static int in_pattern(Ppu *c,uint32_t info,unsigned block) { return get32(c,info+0x20+4*(block/32))>>(31-block%32)&1; }
// Registers a task may expect to survive a system call, plus the blocks of its pattern.
static uint32_t save_task(Ppu *c,SpursSpu *p) {
    Spu *spu=p->spu;
    uint32_t info=p->taskset+TS_INFO+48*p->task,storage=get32(c,info+0x1c),room=storage&127,used=0;
    storage&=~127u;
    if (!storage) return TASK_STAT;
    for (unsigned i=0;i<128;i++) used+=(unsigned)in_pattern(c,info,i);
    if (used>room) return TASK_STAT;
    for (unsigned i=spu->r[1][0]>>11;i<128;i++) if (!in_pattern(c,info,i)) return TASK_STAT; // the stack has to be saved
    if (!ppu_at(c,storage,0x400+(size_t)room*0x800)) return TASK_NOMEM;
    for (unsigned i=0;i<50;i++) for (unsigned k=0;k<4;k++) ppu_write32(c,storage+16*i+4*k,spu->r[i==0?0:i==1?1:78+i][k]);
    for (unsigned k=0;k<4;k++) ppu_write32(c,storage+0x320+4*k,spu->fpscr[k]);
    ppu_write32(c,storage+0x330,spu->tag_mask); ppu_write32(c,storage+0x334,spu->event_mask);
    uint32_t to=storage+0x400;
    for (unsigned i=6;i<128;i++) if (in_pattern(c,info,i)) {
        uint32_t at=to+((i-6)<<11);
        uint8_t *m=ppu_at(c,at,0x800);
        if (!m) return TASK_NOMEM;
        spu_ls_read(spu,i<<11,m,0x800);
        ppu_dirty(c,at,0x800);
    }
    return 0;
}
static uint32_t start_task(Ppu *c,SpursSpu *p,int resumed) {
    Spu *spu=p->spu;
    uint32_t set=p->taskset,info=set+TS_INFO+48*p->task,elf=get32(c,info+0x14)&~7u,entry=0,lowest=TASK_TOP,rc=0;
    if (!resumed || ts8(c,set+TS_CLEAR_LS)) clear_ls(spu,TASK_TOP);
    int whole=1;
    for (unsigned i=6;i<128 && resumed;i++) whole&=in_pattern(c,info,i);
    if (!resumed || !whole) if ((rc=load_task(c,spu,elf,resumed,&entry,&lowest))) return rc;
    // What the runtime of a task finds below its program
    uint8_t line[128];
    const uint8_t *head=ppu_at(c,set,128);
    if (!head) return TASK_NOMEM;
    memcpy(line,head,128);
    spu_ls_write(spu,TASKSET_CONTEXT,line,128);
    const uint8_t *own=ppu_at(c,info,48);
    if (own) { memcpy(line,own,48); spu_ls_write(spu,TASKSET_CONTEXT+0x80,line,48); }
    ls32(spu,0x1c0,0); ls32(spu,0x1c4,p->owner->address); ls32(spu,0x1c8,(uint32_t)(p-p->owner->spu)); ls32(spu,0x1cc,31); ls32(spu,0x1dc,p->wid);
    ls32(spu,0x27b8,0); ls32(spu,0x27bc,set); ls32(spu,0x27c0,0x100); ls32(spu,0x27c4,SPURS_SYSCALL); ls32(spu,0x27cc,(uint32_t)(p-p->owner->spu));
    ls32(spu,0x27d0,31); ls32(spu,0x27d4,p->task); ls32(spu,0x2fb8,TASKSET_CONTEXT); ls32(spu,0x2fbc,lowest);
    ls32(spu,SPURS_SYSCALL,SPURS_STOP); ls32(spu,SPURS_SYSCALL+4,0x35000000); // stop, then bi $lr
    if (!resumed) {
        memset(spu->r,0,sizeof spu->r);
        for (unsigned k=0;k<4;k++) spu->r[3][k]=get32(c,info+4*k);
        spu->r[4][0]=get32(c,set+TS_ARGS); spu->r[4][1]=get32(c,set+TS_ARGS+4); spu->r[4][2]=0; spu->r[4][3]=p->owner->address;
        spu->r[1][0]=0x3ffd0;
        spu->pc=entry&SPU_MASK;
    } else {
        uint32_t storage=get32(c,info+0x1c)&~127u;
        for (unsigned i=0;i<50;i++) for (unsigned k=0;k<4;k++) spu->r[i==0?0:i==1?1:78+i][k]=get32(c,storage+16*i+4*k);
        for (unsigned k=0;k<4;k++) spu->fpscr[k]=get32(c,storage+0x320+4*k);
        spu->tag_mask=get32(c,storage+0x330); spu->event_mask=get32(c,storage+0x334);
        for (unsigned i=6;i<128;i++) if (in_pattern(c,info,i)) { const uint8_t *m=ppu_at(c,storage+0x400+((i-6)<<11),0x800); if (!m) return TASK_NOMEM; spu_ls_write(spu,i<<11,m,0x800); }
        memset(spu->r[3],0,16);
        spu->pc=spu->r[0][0]&SPU_MASK;
    }
    spu->state=SPU_RUNNING;
    spu->deferred=spu->fault=spu->passes=0;
    p->active=1;
    ++p->owner->session->report->spurs_dispatches;
    return 0;
}
#include "jobs.inc"
static SpuStatus spurs_service(Spu *spu,uint32_t code) {
    DEFER(spu);
    SpursSpu *p=spu->user;
    Session *s=p->owner->session;
    Ppu *c=spurs_cpu(s);
    if (code==JOB_STOP && p->active) { // a job returned
        spu_drain(spu);
        p->active=0; spu->state=SPU_STOPPED;
        ++s->report->jobs_finished;
        return SPU_OK;
    }
    if (code!=SPURS_STOP || !p->active) { s->report->spu_error="SPURS task stopped outside a system call"; return SPU_UNKNOWN; }
    uint32_t number=spu->r[3][0],rc=0;
    int leave=0,answer;
    if (!(number&16)) spu_drain(spu);
    ++s->report->spurs_syscalls;
    #define ASK(kind) if ((answer=taskset_request(c,p->taskset,(kind),p->task,NULL,NULL))==-1) { s->report->spu_error="inconsistent SPURS taskset state"; return SPU_UNKNOWN; }
    switch (number&15) {
    case 0: ASK(ASK_DESTROY); leave=1; ++s->report->spurs_finished; break;
    case 1: ASK(ASK_POLL); if (answer && !(rc=save_task(c,p))) { ASK(ASK_YIELD); leave=1; } break;
    case 2: ASK(ASK_POLL_SIGNAL); if (!answer && !(rc=save_task(c,p))) { ASK(ASK_WAIT); leave=!answer; } break;
    case 3: ASK(ASK_POLL); rc=answer?1:0; break; // another task could run
    case 4: if (!(rc=save_task(c,p))) { ASK(ASK_WAIT_FLAG); if (answer==1) leave=1; else rc=(uint32_t)answer; } break;
    default: rc=TASK_NOSYS;
    }
    #undef ASK
    if (leave) { p->active=0; spu->state=SPU_STOPPED; }
    else { spu->r[3][0]=rc; spu->r[3][1]=spu->r[3][2]=spu->r[3][3]=0; }
    return SPU_OK;
}
static SpuStatus spurs_request(Spu *spu,uint32_t value) { // events to queues attached to the instance
    DEFER(spu);
    SpursSpu *p=spu->user;
    Session *s=p->owner->session;
    unsigned code=value>>24;
    if (!spu->out_full || code>=128) { s->report->spu_error="unknown SPU interrupt mailbox request"; return SPU_UNKNOWN; }
    QueueEvent e={{SPU_EVENT_USER,p->thread,(uint64_t)(code&63)<<32|(value&0xffffff),spu->out}};
    uint32_t q=p->owner->port[code&63],rc=!find_queue(s,q)?E_NOTCONN:queue_send(s,q,&e)?0:E_BUSY;
    spu->out_full=0;
    if (code<64) spu_mail(spu,rc);
    return SPU_OK;
}
static const SpuHooks spurs_hooks={spurs_service,spurs_request,spu_remote,spu_timebase};

static int spurs_live(const Session *s) {
    for (unsigned i=0;i<SPURS;i++) if (s->spurs[i]) for (unsigned k=0;k<s->spurs[i]->count;k++) if (s->spurs[i]->spu[k].active) return 1;
    return 0;
}
static unsigned contention(const Spurs *o,uint32_t wid) { unsigned n=0; for (unsigned i=0;i<o->count;i++) n+=o->spu[i].active && o->spu[i].wid==wid; return n; }
// Picks the taskset with the best priority on this SPU that has something to run.
static PpuStatus spurs_select(Ppu *c,Spurs *o,SpursSpu *p) {
    Session *s=o->session;
    unsigned slot=(unsigned)(p-o->spu),best=16;
    uint32_t found=0,wid=0;
    for (uint32_t w=0;w<16;w++) {
        if (!(get32(c,o->address+WS_ENABLED)>>(31-w)&1) || ts8(c,o->address+WS_STATE+w)!=2) continue;
        uint32_t info=o->address+WS_INFO+32*w,set=get32(c,info+12);
        unsigned priority=ts8(c,info+0x18+slot),most=ts8(c,o->address+0x50+w)&15;
        if (!priority || priority>=best || contention(o,w)>=most) continue;
        int jobs=get32(c,info+4)==WORK_JOBS,can=jobs?job_ready(c,o,w,set):taskset_request(c,set,ASK_POLL,0,NULL,NULL);
        if (can<0) { s->report->spu_error="inconsistent SPURS taskset state"; return PPU_UNSUPPORTED; }
        if (can) { best=priority; found=set; wid=w; }
    }
    if (!found) return PPU_OK;
    if (get32(c,o->address+WS_INFO+32*wid+4)==WORK_JOBS) { job_advance(c,o,p,wid,found); return PPU_OK; }
    unsigned task=128; int resumed=0;
    taskset_request(c,found,ASK_SELECT,0,&task,&resumed);
    if (task>127) return PPU_OK;
    p->taskset=found; p->wid=wid; p->task=task;
    uint32_t rc=start_task(c,p,resumed);
    if (rc) { s->report->spu_error="SPURS task image or context is not usable"; return PPU_UNSUPPORTED; }
    return PPU_OK;
}
// Dispatches tasks to free SPUs and finishes shutdowns, for the worker threads.
static PpuStatus spurs_schedule(Session *s,Spurs *o,unsigned *room) {
    Ppu *c=spurs_cpu(s);
    for (unsigned k=0;k<o->count && *room;k++) {
        if (!o->spu[k].active) { PpuStatus rc=spurs_select(c,o,o->spu+k); if (rc) return rc; }
        if (o->spu[k].active) --*room;
    }
    for (uint32_t w=0;w<16;w++) if (ts8(c,o->address+WS_STATE+w)==3 && !contention(o,w)) set8(c,o->address+WS_STATE+w,4);
    return PPU_OK;
}
static PpuStatus spurs_slice(Session *s,unsigned budget,unsigned *room) {
    Ppu *c=spurs_cpu(s);
    for (unsigned i=0;i<SPURS;i++) {
        Spurs *o=s->spurs[i];
        if (!o) continue;
        for (unsigned k=0;k<o->count && *room;k++) {
            SpursSpu *p=o->spu+k;
            if (!p->active) { PpuStatus rc=spurs_select(c,o,p); if (rc) return rc; }
            if (!p->active) continue;
            --*room;
            s->report->spu_thread=p->thread;
            SpuStatus rc=spu_run(p->spu,budget);
            if (p->active && p->spu->state==SPU_HALT) { s->report->spu_error="SPU halt instruction"; rc=SPU_UNKNOWN; }
            if (rc) { spu_blame(s,rc); s->report->spu_last=s->report->spu; memcpy(s->report->spu_registers,p->spu->r,sizeof p->spu->r); return result(rc); }
        }
        // Shutdown completes once nothing in the taskset can run any more.
        for (uint32_t w=0;w<16;w++) if (ts8(c,o->address+WS_STATE+w)==3 && !contention(o,w)) set8(c,o->address+WS_STATE+w,4);
    }
    return PPU_OK;
}
static int work_ready(Ppu *c,Spurs *o,uint32_t w) {
    uint32_t info=o->address+WS_INFO+32*w,data=get32(c,info+12);
    return get32(c,info+4)==WORK_JOBS?job_ready(c,o,w,data):taskset_request(c,data,ASK_POLL,0,NULL,NULL)==1;
}
static int spurs_ready(Session *s) { // a task or a job could be dispatched
    Ppu *c=spurs_cpu(s);
    for (unsigned i=0;i<SPURS;i++) if (s->spurs[i]) for (uint32_t w=0;w<16;w++)
        if (get32(c,s->spurs[i]->address+WS_ENABLED)>>(31-w)&1 && ts8(c,s->spurs[i]->address+WS_STATE+w)==2 && work_ready(c,s->spurs[i],w)) return 1;
    return 0;
}
static void free_spurs(Spurs *o) { for (unsigned i=0;i<o->count;i++) free_spu(o->spu[i].spu); free(o); }
static void spurs_release(Session *s) { for (unsigned i=0;i<SPURS;i++) if (s->spurs[i]) { free_spurs(s->spurs[i]); s->spurs[i]=NULL; } }
static PpuStatus again(Ppu *c,Session *s) { c->pc-=4; s->yielded=1; return PPU_OK; } // blocking calls repeat until their condition holds

static uint32_t spurs_initialize(Ppu *c,Session *s,uint32_t at,int32_t n,int32_t spu_priority,int32_t ppu_priority,uint32_t flags) {
    if (!at) return 0x80410711u;
    if (at&127 || !ppu_at(c,at,flags&4?8192:4096)) return 0x80410710u;
    if (n<1 || n>8 || spu_priority<16 || spu_priority>255 || ppu_priority<0 || ppu_priority>3071) return 0x80410702u;
    if (find_spurs(s,at)) return 0x8041070fu;
    if (n>USABLE_SPUS) n=USABLE_SPUS;
    unsigned slot=0;
    while (slot<SPURS && s->spurs[slot]) ++slot;
    Spurs *o=slot<SPURS?calloc(1,sizeof *o):NULL;
    if (!o) return 0x80410704u;
    if (!s->spus && !(s->spus=calloc(1,sizeof *s->spus))) { free(o); return 0x80410704u; }
    o->session=s; o->address=at; o->group=0x04000000u+0x100*(++s->spus->groups_made);
    for (int i=0;i<n;i++) {
        SpursSpu *p=o->spu+i;
        p->spu=new_spu(s,&spurs_hooks);
        if (!p->spu) { free_spurs(o); return 0x80410704u; }
        p->spu->user=p; p->spu->index=(unsigned)i; p->spu->state=SPU_STOPPED;
        p->owner=o; p->thread=(uint32_t)i<<24|(o->group&0xffffff);
        ++o->count;
    }
    uint8_t *m=ppu_at(c,at,flags&4?8192:4096);
    memset(m,0,flags&4?8192:4096);
    ppu_dirty(c,at,flags&4?8192:4096);
    set8(c,at+0x74,flags&1?0x80:0); set8(c,at+0x76,(unsigned)n); set8(c,at+0x77,0xff);
    ppu_write32(c,at+0xd30,o->group);
    for (int i=0;i<n;i++) ppu_write32(c,at+0xd34+4*(uint32_t)i,o->spu[i].thread);
    ppu_write32(c,at+0xd80,flags); ppu_write32(c,at+0xd84,(uint32_t)spu_priority); ppu_write32(c,at+0xd88,(uint32_t)ppu_priority);
    s->spurs[slot]=o;
    ++s->report->spu_groups; s->report->spu_threads+=(unsigned)n;
    return 0;
}
static uint32_t create_taskset(Ppu *c,Session *s,uint32_t at,uint32_t set,uint64_t args,uint32_t priority,uint32_t most,uint32_t size,int clear) {
    if (!at || !set || !priority) return TASK_NULL;
    if ((at|set)&127 || size<TS_BYTES || !ppu_at(c,set,size)) return TASK_ALIGN;
    Spurs *o=find_spurs(s,at);
    if (!o) return TASK_STAT;
    uint8_t p[8];
    for (unsigned i=0;i<8;i++) if ((p[i]=(uint8_t)ts8(c,priority+i))>15) return TASK_INVAL;
    uint32_t enabled=get32(c,at+WS_ENABLED),wid=0;
    while (wid<16 && enabled>>(31-wid)&1) ++wid;
    if (wid==16) return TASK_AGAIN;
    memset(ppu_at(c,set,size),0,size);
    ppu_dirty(c,set,size);
    put64(c,set+TS_SPURS,at); put64(c,set+TS_ARGS,args); set8(c,set+TS_CLEAR_LS,clear); set8(c,set+TS_FLAG_TASK,0x80); ppu_write32(c,set+TS_WID,wid); ppu_write32(c,set+0x1890,size);
    uint32_t info=at+WS_INFO+32*wid;
    put64(c,info,0x200); put64(c,info+8,set); ppu_write32(c,info+16,0x1e40);
    for (unsigned i=0;i<8;i++) set8(c,info+0x18+i,p[i]);
    set8(c,at+0x50+wid,most>8?8:most); set8(c,at+WS_STATUS+wid,0);
    ppu_write32(c,at+WS_ENABLED,enabled|1u<<(31-wid));
    set8(c,at+WS_STATE+wid,2);
    return 0;
}
static uint32_t create_task(Ppu *c,uint32_t set,uint32_t id,uint32_t elf,uint32_t context,uint32_t size,uint32_t pattern,uint32_t argument) {
    if (!set || !elf || !id) return TASK_NULL;
    if (set&127 || elf&15 || context&127) return TASK_ALIGN;
    if (!ppu_at(c,set,TS_BYTES)) return TASK_INVAL;
    uint32_t blocks=0,p[4]={0};
    if (pattern) for (unsigned i=0;i<4;i++) p[i]=get32(c,pattern+4*i);
    if (context) {
        if (size<1024) return TASK_INVAL;
        blocks=size>0x3d400?0x7a:(size-0x400)>>11;
        unsigned used=0;
        for (unsigned i=0;i<4;i++) used+=(unsigned)__builtin_popcount(p[i]);
        if (used>blocks || p[0]>>26) return TASK_INVAL;
    }
    unsigned task=0;
    while (task<128 && task_bit(c,set,TS_ENABLED,task)) ++task;
    if (task==128) return TASK_AGAIN;
    uint32_t info=set+TS_INFO+48*task;
    for (unsigned i=0;i<4;i++) { ppu_write32(c,info+4*i,argument?get32(c,argument+4*i):0); ppu_write32(c,info+0x20+4*i,p[i]); }
    put64(c,info+0x10,elf); put64(c,info+0x18,context|blocks);
    set_bit(c,set,TS_ENABLED,task,1); set_bit(c,set,TS_PENDING,task,1);
    ppu_write32(c,id,task);
    return 0;
}
static uint32_t send_signal(Ppu *c,uint32_t set,uint32_t task) {
    if (!set) return TASK_NULL;
    if (set&127) return TASK_ALIGN;
    if (task>127) return TASK_INVAL;
    if (!task_bit(c,set,TS_ENABLED,task)) return TASK_SRCH;
    set_bit(c,set,TS_SIGNALLED,task,1);
    return 0;
}
// Event flags. SPU tasks change the same structure with their own code.
static uint16_t get16(Ppu *c,uint32_t a) { const uint8_t *p=ppu_at(c,a,2); return p?(uint16_t)(p[0]<<8|p[1]):0; }
static uint32_t flag_error(Ppu *c,uint64_t f) { return !f?TASK_NULL:f&127?TASK_ALIGN:!ppu_at(c,f,128)?TASK_INVAL:0; }
static uint32_t spurs_flag_set(Ppu *c,Session *s,uint32_t f,uint16_t bits) {
    unsigned direction=ts8(c,f+14);
    if (!direction) return TASK_PERM; // only between SPU tasks
    uint16_t events=get16(c,f)|bits,pending=get16(c,f+2),mask=get16(c,f+4),slots=get16(c,f+8),modes=get16(c,f+10),clear=0,wakes=0;
    if (direction==3 && mask) {
        uint16_t got=events&mask;
        unsigned slot=ts8(c,f+6);
        if (!(mask&~got) || (!(slot&15) && got)) { set8(c,f+7,1); put16g(c,f+4,0); put16g(c,f+0x30+2*(slot>>4),got); clear=got; }
    }
    for (unsigned j=0;j<16;j++) if ((slots&~pending)>>j&1) {
        unsigned i=15-j;
        uint16_t want=get16(c,f+0x10+2*i),got=events&want;
        if (!(want&~got) || (!(modes>>j&1) && got)) { clear|=got; wakes|=(uint16_t)(1u<<j); put16g(c,f+0x30+2*i,got); }
    }
    if (ts8(c,f+15)==0) events&=(uint16_t)~clear;
    put16g(c,f,events); put16g(c,f+2,pending|wakes);
    for (unsigned i=0;i<16;i++) if (wakes&(0x8000>>i)) {
        uint32_t set=get32(c,f+0x74);
        if (ts8(c,f+13)) set=get32(c,set+WS_INFO+32*(ts8(c,f+0x60+i)&15)+12);
        uint32_t rc=send_signal(c,set,ts8(c,f+0x50+i));
        if (rc) return rc;
    }
    (void)s;
    return 0;
}
static PpuStatus spurs_flag_wait(Ppu *c,Session *s,uint32_t f,uint32_t out,unsigned mode,int block) {
    GuestThread *self=s->threads+s->current;
    unsigned direction=ts8(c,f+14);
    if (!pointer(c,out,2,2)) return PPU_BAD_ADDRESS;
    if (self->mode==f) { // woken or not, this thread owns the wait
        if (!ts8(c,f+7)) return again(c,s);
        put16g(c,out,get16(c,f+0x30+2*(ts8(c,f+6)>>4)));
        set8(c,f+7,0); self->mode=0;
        for (unsigned i=0;i<QUEUES;i++) if (s->queues[i].id && s->queues[i].id==get32(c,f+0x7c)) s->queues[i].count=0; // events the SPU side sent along
        return reply(c,0);
    }
    if (mode>1) return reply(c,TASK_INVAL);
    if (direction!=1 && direction!=3) return reply(c,TASK_PERM);
    if (block && ts8(c,f+12)==0xff) return reply(c,TASK_STAT);
    if (get16(c,f+4) || ts8(c,f+7)) return reply(c,TASK_BUSY);
    uint16_t want=get16(c,out),events=get16(c,f),got=events&want;
    if (!(want&~got) || (!mode && got)) {
        if (!ts8(c,f+15)) put16g(c,f,events&(uint16_t)~got);
        put16g(c,out,got);
        return reply(c,0);
    }
    if (!block) return reply(c,TASK_BUSY);
    unsigned slot=0;
    if (direction==3) {
        uint16_t used=get16(c,f+8);
        unsigned i=0;
        while (i<16 && used>>i&1) ++i;
        if (i==16) return reply(c,TASK_BUSY);
        slot=15-i;
    }
    set8(c,f+6,slot<<4|mode); put16g(c,f+4,want);
    self->mode=f;
    return again(c,s);
}
static int attach_port(Spurs *o,uint32_t queue,unsigned from,unsigned to) {
    for (unsigned p=from;p<=to;p++) if (!find_queue(o->session,o->port[p])) { o->port[p]=queue; return (int)p; }
    return -1;
}
static PpuStatus spurs_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4],d=(uint32_t)g[5],id=(uint32_t)g[11];
    Spurs *o=find_spurs(s,a);
    if (id>=H_CELLSPURSCREATEJOBCHAIN && id<=H_CELLSPURSADDURGENTCALL) return jobs_call(c,s);
    switch (id) {
    // Instance
    case H_CELLSPURSATTRIBUTEINITIALIZE:
        if (!a) return reply(c,0x80410711u);
        if (a&7 || !pointer(c,a,512,8)) return reply(c,0x80410710u);
        memset(ppu_at(c,a,512),0,512); ppu_dirty(c,a,512);
        for (unsigned i=0;i<5;i++) ppu_write32(c,a+4*i,(uint32_t)g[4+i]);
        set8(c,a+0x14,(unsigned)g[9]&1);
        return reply(c,0);
    case H_CELLSPURSATTRIBUTESETNAMEPREFIX: {
        if (!pointer(c,a,512,8) || !pointer(c,b,d,1)) return reply(c,0x80410711u);
        if (d>15) return reply(c,0x80410702u);
        for (unsigned i=0;i<d;i++) set8(c,a+0x15+i,ts8(c,b+i));
        ppu_write32(c,a+0x24,d);
        return reply(c,0);
    }
    case H_CELLSPURSATTRIBUTESETSPUTHREADGROUPTYPE:
        if (!pointer(c,a,512,8)) return reply(c,0x80410711u);
        if (b && b!=0x18) return reply(c,0x80410702u);
        ppu_write32(c,a+0x28,(get32(c,a+0x28)&~0x20000000u)|(b?0x20000000u:0));
        return reply(c,0);
    case H_CELLSPURSINITIALIZE: return reply(c,spurs_initialize(c,s,a,(int32_t)b,(int32_t)d,(int32_t)g[6],g[7]&1));
    case H_CELLSPURSINITIALIZEWITHATTRIBUTE: case H_CELLSPURSINITIALIZEWITHATTRIBUTE2:
        if (!pointer(c,b,512,8)) return reply(c,0x80410711u);
        if (get32(c,b)>2) return reply(c,0x80410702u);
        {
            uint32_t rc=spurs_initialize(c,s,a,(int32_t)get32(c,b+8),(int32_t)get32(c,b+12),(int32_t)get32(c,b+16),get32(c,b+0x28)|ts8(c,b+0x14)|(id==H_CELLSPURSINITIALIZEWITHATTRIBUTE2?4u:0)),n=get32(c,b+0x24);
            if (!rc && n<16) { for (uint32_t i=0;i<n;i++) set8(c,a+0xd8c+i,ts8(c,b+0x15+i)); set8(c,a+0xd9b,n); }
            return reply(c,rc);
        }
    // Tasksets and tasks
    case H_CELLSPURSCREATETASKSET: return reply(c,create_taskset(c,s,a,b,g[5],(uint32_t)g[6],(uint32_t)g[7],TS_BYTES,0));
    case H_CELLSPURSTASKSETATTRIBUTEINITIALIZE: // attribute, revision, sdk, args, priority, contention
        if (!a || !g[7]) return reply(c,TASK_NULL);
        if (!pointer(c,a,512,8)) return reply(c,TASK_ALIGN);
        for (unsigned i=0;i<8;i++) if (ts8(c,(uint32_t)g[7]+i)>15) return reply(c,TASK_INVAL);
        memset(ppu_at(c,a,512),0,512); ppu_dirty(c,a,512);
        ppu_write32(c,a,b); ppu_write32(c,a+4,d); put64(c,a+8,g[6]);
        for (unsigned i=0;i<8;i++) set8(c,a+16+i,ts8(c,(uint32_t)g[7]+i));
        ppu_write32(c,a+0x18,(uint32_t)g[8]); ppu_write32(c,a+0x20,TS_BYTES);
        return reply(c,0);
    case H_CELLSPURSTASKSETATTRIBUTESETNAME: if (!pointer(c,a,512,8)) return reply(c,TASK_NULL); ppu_write32(c,a+0x1c,b); return reply(c,0);
    case H_CELLSPURSTASKSETATTRIBUTEENABLECLEARLS: if (!pointer(c,a,512,8)) return reply(c,TASK_NULL); ppu_write32(c,a+0x24,b!=0); return reply(c,0);
    case H_CELLSPURSCREATETASKSETWITHATTRIBUTE:
        if (!pointer(c,d,512,8)) return reply(c,TASK_NULL);
        if (get32(c,d)!=1) return reply(c,TASK_INVAL);
        return reply(c,create_taskset(c,s,a,b,(uint64_t)get32(c,d+8)<<32|get32(c,d+12),d+16,get32(c,d+0x18),get32(c,d+0x20),(int32_t)get32(c,d+0x24)>0));
    case H_CELLSPURSCREATETASK: return reply(c,create_task(c,a,b,d,(uint32_t)g[6],(uint32_t)g[7],(uint32_t)g[8],(uint32_t)g[9]));
    case H_CELLSPURSSENDSIGNAL: return reply(c,send_signal(c,a,b));
    case H_CELLSPURSGETTASKSETID:
        if (!a || !b) return reply(c,TASK_NULL);
        if (a&127 || !pointer(c,a,TS_BYTES,128)) return reply(c,TASK_ALIGN);
        ppu_write32(c,b,get32(c,a+TS_WID));
        return reply(c,0);
    case H_CELLSPURSSHUTDOWNTASKSET: case H_CELLSPURSJOINTASKSET: {
        if (!a) return reply(c,TASK_NULL);
        if (!pointer(c,a,TS_BYTES,128)) return reply(c,TASK_ALIGN);
        uint32_t at=get32(c,a+TS_SPURS+4),wid=get32(c,a+TS_WID);
        if (wid>15 || !find_spurs(s,at)) return reply(c,TASK_INVAL);
        unsigned state=ts8(c,at+WS_STATE+wid);
        if (id==H_CELLSPURSSHUTDOWNTASKSET) { if (state<2) return reply(c,TASK_STAT); if (state==2) set8(c,at+WS_STATE+wid,contention(find_spurs(s,at),wid)?3:4); return reply(c,0); }
        if (state<3) return reply(c,TASK_STAT); // nothing was asked to end
        if (state==3) return again(c,s);
        ppu_write32(c,at+WS_ENABLED,get32(c,at+WS_ENABLED)&~(1u<<(31-wid)));
        set8(c,at+WS_STATE+wid,0);
        return reply(c,0);
    }
    // Event flags
    case H_CELLSPURSEVENTFLAGINITIALIZE: { // spurs, taskset, flag, clear mode, direction
        uint32_t rc=flag_error(c,d);
        if (rc) return reply(c,rc);
        if (!a && !b) return reply(c,TASK_NULL);
        if ((a|b)&127) return reply(c,TASK_ALIGN);
        if (g[6]>1 || g[7]>3) return reply(c,TASK_INVAL);
        memset(ppu_at(c,d,128),0,128); ppu_dirty(c,d,128);
        set8(c,d+12,0xff); set8(c,d+13,!b); set8(c,d+14,(unsigned)g[7]); set8(c,d+15,(unsigned)g[6]);
        put64(c,d+0x70,b?b:a);
        return reply(c,0);
    }
    case H_CELLSPURSEVENTFLAGATTACHLV2EVENTQUEUE: case H_CELLSPURSEVENTFLAGDETACHLV2EVENTQUEUE: {
        uint32_t rc=flag_error(c,a);
        if (rc) return reply(c,rc);
        unsigned direction=ts8(c,a+14),port=ts8(c,a+12);
        if (direction!=1 && direction!=3) return reply(c,TASK_PERM);
        uint32_t at=get32(c,a+0x74);
        if (!ts8(c,a+13)) at=get32(c,at+TS_SPURS+4);
        Spurs *own=find_spurs(s,at);
        if (!own) return reply(c,TASK_STAT);
        if (id==H_CELLSPURSEVENTFLAGDETACHLV2EVENTQUEUE) {
            if (port==0xff) return reply(c,TASK_STAT);
            if (get16(c,a+4) || ts8(c,a+7)) return reply(c,TASK_BUSY);
            EventQueue *q=find_queue(s,own->port[port&63]);
            if (q) { free(q->items); *q=(EventQueue){0}; }
            own->port[port&63]=0; set8(c,a+12,0xff);
            return reply(c,0);
        }
        if (port!=0xff) return reply(c,TASK_STAT);
        EventQueue *q=new_queue(s,1,16,0);
        if (!q) return reply(c,TASK_AGAIN);
        int p=attach_port(own,q->id,16,63);
        if (p<0) return reply(c,TASK_AGAIN);
        set8(c,a+12,(unsigned)p); ppu_write32(c,a+0x7c,q->id);
        return reply(c,0);
    }
    case H_CELLSPURSEVENTFLAGSET: { uint32_t rc=flag_error(c,a); return reply(c,rc?rc:spurs_flag_set(c,s,a,(uint16_t)b)); }
    case H_CELLSPURSEVENTFLAGCLEAR: { uint32_t rc=flag_error(c,a); if (!rc) put16g(c,a,get16(c,a)&(uint16_t)~b); return reply(c,rc); }
    case H_CELLSPURSEVENTFLAGWAIT: case H_CELLSPURSEVENTFLAGTRYWAIT: {
        uint32_t rc=flag_error(c,a);
        return rc?reply(c,rc):spurs_flag_wait(c,s,a,b,d,id==H_CELLSPURSEVENTFLAGWAIT);
    }
    case H_CELLSPURSEVENTFLAGGETDIRECTION: case H_CELLSPURSEVENTFLAGGETCLEARMODE: {
        uint32_t rc=flag_error(c,a);
        if (rc || !b) return reply(c,rc?rc:TASK_NULL);
        ppu_write32(c,b,ts8(c,a+(id==H_CELLSPURSEVENTFLAGGETDIRECTION?14:15)));
        return reply(c,0);
    }
    }
    // Everything else works on an initialized instance.
    if (!a) return reply(c,0x80410711u);
    if (!o) return reply(c,0x8041070fu);
    switch (id) {
    case H_CELLSPURSFINALIZE:
        if (get32(c,a+WS_ENABLED)) return reply(c,0x8041070fu);
        for (unsigned i=0;i<SPURS;i++) if (s->spurs[i]==o) s->spurs[i]=NULL;
        free_spurs(o);
        return reply(c,0);
    case H_CELLSPURSGETINFO: { // see CellSpursInfo in RPCS3
        if (!b) return reply(c,0x80410711u);
        if (!pointer(c,b,280,8)) return PPU_BAD_ADDRESS;
        memset(ppu_at(c,b,280),0,280); ppu_dirty(c,b,280);
        uint32_t flags=get32(c,a+0xd80),n=ts8(c,a+0xd9b);
        ppu_write32(c,b,o->count); ppu_write32(c,b+4,get32(c,a+0xd84)); ppu_write32(c,b+8,get32(c,a+0xd88));
        set8(c,b+12,flags&1); set8(c,b+13,flags>>2&1);
        ppu_write32(c,b+0x24,o->group);
        for (unsigned i=0;i<o->count;i++) ppu_write32(c,b+0x28+4*i,o->spu[i].thread);
        for (uint32_t i=0;i<n && i<15;i++) set8(c,b+0x58+i,ts8(c,a+0xd8c+i));
        ppu_write32(c,b+0x68,n);
        return reply(c,0);
    }
    case H_CELLSPURSGETNUMSPUTHREAD: if (!b) return reply(c,0x80410711u); ppu_write32(c,b,o->count); return reply(c,0);
    case H_CELLSPURSGETSPUTHREADGROUPID: if (!b) return reply(c,0x80410711u); ppu_write32(c,b,o->group); return reply(c,0);
    case H_CELLSPURSGETSPUTHREADID: { // spurs, thread*, in/out count*
        if (!b || !d) return reply(c,0x80410711u);
        uint32_t n=get32(c,d); if (n>o->count) n=o->count;
        for (uint32_t i=0;i<n;i++) ppu_write32(c,b+4*i,o->spu[i].thread);
        ppu_write32(c,d,n);
        return reply(c,0);
    }
    case H_CELLSPURSSETMAXCONTENTION: if (b>15 || !(get32(c,a+WS_ENABLED)>>(31-b)&1)) return reply(c,0x80410802u); set8(c,a+0x50+b,d>8?8:d); return reply(c,0);
    case H_CELLSPURSSETPRIORITIES:
        if (b>15 || !(get32(c,a+WS_ENABLED)>>(31-b)&1)) return reply(c,0x80410802u);
        for (unsigned i=0;i<8;i++) if (ts8(c,d+i)>15) return reply(c,0x80410802u);
        for (unsigned i=0;i<8;i++) set8(c,a+WS_INFO+32*b+0x18+i,ts8(c,d+i));
        return reply(c,0);
    case H_CELLSPURSWAKEUP: return reply(c,0); // instances never sleep here: dispatch looks at the tasksets directly
    case H_CELLSPURSLOOKUPTASKSETADDRESS:
        if (d>15 || !(get32(c,a+WS_ENABLED)>>(31-d)&1)) return reply(c,TASK_SRCH);
        ppu_write32(c,b,get32(c,a+WS_INFO+32*d+12));
        return reply(c,0);
    case H_CELLSPURSATTACHLV2EVENTQUEUE: { // spurs, queue, port*, dynamic
        if (!pointer(c,d,1,1)) return reply(c,0x80410711u);
        if (!find_queue(s,b)) return reply(c,0x80410705u);
        unsigned wish=ts8(c,d);
        int p=g[6]&1?attach_port(o,b,16,63):wish>15?-2:find_queue(s,o->port[wish])?-1:attach_port(o,b,wish,wish);
        if (p<0) return reply(c,p==-2?0x80410702u:0x8041070au);
        set8(c,d,(unsigned)p);
        return reply(c,0);
    }
    case H_CELLSPURSDETACHLV2EVENTQUEUE: if (b>63 || !o->port[b]) return reply(c,0x80410705u); o->port[b]=0; return reply(c,0);
    default: return PPU_UNSUPPORTED;
    }
}

// Bookkeeping of the workers: services, new schedule, statistics.
static PpuStatus crew_error(Session *s,Spu *spu,SpuStatus rc) {
    spu_blame(s,rc);
    s->report->spu_last=s->report->spu;
    memcpy(s->report->spu_registers,spu->r,sizeof spu->r);
    return result(rc);
}
static PpuStatus crew_slice(Session *s,int *progress) {
    Crew *w=s->crew;
    uint64_t wall=platform_microseconds();
    __atomic_store_n(&s->shared_time,guest_now(s),__ATOMIC_RELAXED);
    int waiting=s->threads[s->current].state!=READY,scheduled=0;
    for (unsigned i=0;i<SPURS;i++) scheduled|=s->spurs[i]!=NULL;
    // A new round stops every worker. SPURS needs it often, because tasks change its state with their own atomics.
    // Plain groups only need it when an SPU asks, which raises attention, or to notice that nothing moves.
    unsigned every=!scheduled?1000:waiting?50:500;
    *progress=0;
    if (!__atomic_exchange_n(&w->attention,0,__ATOMIC_ACQ_REL) && wall-w->published<every) { *progress=w->calm<4; if (waiting) kernel_sleep(s,20,0); return PPU_OK; }
    crew_hold(s);
    SpuStats *stats=&s->report->spu;
    uint64_t before=stats->steps;
    unsigned room=USABLE_SPUS,n=0,stuck=0;
    PpuStatus failed=PPU_OK;
    if (w->code_full) { spu_jit_reset(s->spu_jit); w->code_full=0; }
    // What the workers left behind
    for (unsigned i=0;i<w->count && !failed;i++) {
        Spu *spu=w->run[i];
        crew_merge(s,spu);
        if (!spu->deferred) { stuck+=spu->passes>1; continue; }
        if (spu->hooks==&managed_hooks) s->report->spu_thread=((SpuThread*)spu->user)->id;
        if (spu->hooks==&spurs_hooks) s->report->spu_thread=((SpursSpu*)spu->user)->thread;
        SpuStatus rc=(SpuStatus)spu->fault;
        uint64_t old=spu->own.steps;
        spu->fault=0;
        if (!rc && spu->state==SPU_RUNNING) rc=spu_run(spu,1); // the service itself
        if (spu->state==SPU_HALT && spu->hooks!=&raw_hooks) { s->report->spu_error="SPU halt instruction"; rc=SPU_UNKNOWN; }
        if (rc) failed=crew_error(s,spu,rc);
        spu->deferred=spu->state==SPU_RUNNING && spu->stalled;
        if (spu->deferred) crew_alert(w); else spu->passes=0;
        stuck+=spu->own.steps==old;
        crew_merge(s,spu);
    }
    w->count=0;
    // The next schedule: RawSPUs, SPURS instances, then groups by priority.
    for (unsigned i=0;i<s->limit;i++) if (s->raw[i]) { --room; if (raw_running(s->raw[i]) && n<CREW_RUN) w->run[n++]=s->raw[i]; }
    for (unsigned i=0;i<SPURS && !failed;i++) if (s->spurs[i]) {
        failed=spurs_schedule(s,s->spurs[i],&room);
        for (unsigned k=0;k<s->spurs[i]->count;k++) if (s->spurs[i]->spu[k].active && n<CREW_RUN) w->run[n++]=s->spurs[i]->spu[k].spu;
    }
    for (unsigned tried=0;s->spus && !failed;) {
        int pick=-1;
        for (int i=0;i<GROUPS;i++) {
            SpuGroup *g=s->spus->group[i],*p=pick<0?NULL:s->spus->group[pick];
            if (!g || tried>>i&1 || g->state!=G_RUNNING || g->suspended) continue;
            if (!p || g->priority<p->priority || (g->priority==p->priority && g->served<p->served)) pick=i;
        }
        if (pick<0) break;
        tried|=1u<<pick;
        SpuGroup *g=s->spus->group[pick];
        if (g->running>room) continue;
        for (unsigned i=0;i<g->count;i++) {
            Spu *spu=g->thread[i]->spu;
            if (spu->state==SPU_RUNNING && !(g->waiting && g->waiting!=(int)i+1) && n<CREW_RUN) w->run[n++]=spu;
        }
        room-=g->count<room?g->count:room;
        g->served=++s->spus->clock;
    }
    w->count=n;
    if (stats->steps!=before) { w->calm=0; w->merged+=stats->steps-before; }
    else if (stuck>=n && w->calm<100) ++w->calm; // every SPU was tried and waits for something
    *progress=w->calm<4;
    w->published=wall;
    crew_release(s);
    if (waiting && stats->steps==before) kernel_sleep(s,20,0);
    return failed;
}
