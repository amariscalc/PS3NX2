// SPDX-License-Identifier: MIT
#include "trophy.h"
#include "guest.h"
#include "vfs.h"
#include "iso9660.h"
#include "loader.h"
#include "platform.h"
#include "gpu.h"
#include "host_lock.h"
#include "pace.h"
#include "image_decode.h"
#include "ppu_jit.h"
#include "raw_spu.h"
#include "spu_jit.h"
#include "self.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { uint64_t word[4]; } QueueEvent;
typedef struct { unsigned id,head,count,capacity,type; int audio; uint64_t key; QueueEvent *items; } EventQueue;
typedef struct { unsigned id,queue; uint64_t name; } EventPort;
typedef struct { unsigned id,single; uint64_t pattern; } EventFlag;
typedef struct {
    unsigned id,kind,mutex,recursive,owner,count,max,light;
    uint32_t guest; // sys_lwmutex_t mirror
} SyncObject;
typedef struct { uint32_t id,queue,running; uint64_t name,data[2],expire,period; } GuestTimer;
typedef struct { uint64_t lr,sp,toc; unsigned kind; uint32_t arg,extra; } Callback;
typedef struct { uint32_t base,size; int used,first; } HeapBlock;
typedef struct { uint32_t base,size,container; } Allocation;
typedef struct { uint32_t id,size,used; } Container;
enum { POOLS=32, SYSTEM_MODULES=64 };
typedef struct { uint32_t id,chunk,size,block,count,available; uint32_t *list; } MemoryPool;
typedef struct { uint32_t id,size,align,views; uint8_t *host; int window; } SharedBlock; // window: area whose host memory it sits in, plus one
// Titles map many small blocks next to each other and treat them as one buffer, so the start of every reserved
// area has one span of host memory behind it. state: 1 taken, 2 written before.
typedef struct { uint8_t *host; uint8_t state[4096]; int failed; } Window;
typedef struct { int state,ring; uint32_t channels,blocks,position; float level; uint64_t tag,stamp; } AudioPort; // 1 ready, 2 running
typedef struct { uint32_t opd,argument; } Interrupt;
typedef struct { uint32_t opd,argument[5]; } Posted;
typedef struct { char name[16]; int read_only; uint32_t callback,user; TrophySet *set; } TrophyContext;
enum { TROPHY_CONTEXTS=4 };
typedef struct { uint32_t control,opd,id,fd,buffer; uint64_t offset,size; int write; } AioJob;
enum { MAX_FILE=64*1024*1024, THREADS=64, CALLBACKS=8, OBJECTS=2048, QUEUES=64, PORTS=64, FLAGS=64,
       TIMERS=32, CONTAINERS=16, SHARED=512, INTERRUPTS=16, POSTED=320, INTERRUPT_THREAD=0x1fffffe };
enum { MUTEX=1, SEMAPHORE, CONDITION, RWLOCK };
// Fixed windows of the guest address space, following the LV2 layout.
enum { CONTEXT=0x40000000, VRAM=64*1024*1024 };
#define VIDEO 0xc0000000u
#define E_AGAIN 0x80010001u
#define E_INVAL 0x80010002u
#define E_NOMEM 0x80010004u
#define E_SRCH 0x80010005u
#define E_NOENT 0x80010006u
#define E_DEADLK 0x80010008u
#define E_PERM 0x80010009u
#define E_BUSY 0x8001000au
#define E_TIMEDOUT 0x8001000bu
#define E_ALIGN 0x80010010u
#define E_ISCONN 0x80010015u
#define E_NOTCONN 0x80010016u
#define E_IO 0x8001002bu
#define PRX_UNKNOWN 0x8001112eu
#define PRX_ALREADY_STARTED 0x80011133u
#define PRX_NOT_STARTED 0x80011134u
#define PRX_ALREADY_STOPPED 0x80011135u
#define PRX_NOT_REMOVABLE 0x80011138u
#define PRX_UNSUPPORTED 0x80011148u
#define SYSMODULE_DUPLICATED 0x80012001u
#define SYSMODULE_UNKNOWN 0x80012002u
#define SYSMODULE_UNLOADED 0x80012003u
#define SYSMODULE_FATAL 0x800120ffu
#define SYSUTIL_VALUE 0x8002b102u
#define VIDEO_ILLEGAL 0x8002b222u
#define VIDEO_RANGE 0x8002b223u
#define VIDEO_NO_DEVICE 0x8002b224u
#define VIDEO_NO_OUTPUT 0x8002b225u
#define VIDEO_NO_MODE 0x8002b226u
enum { OSK_TEXT=512 };
struct SaveJob { int step,store; uint32_t area,buffer,fixed,stat,file,user,done; char dir[33]; unsigned thread; }; // see savedata.inc
typedef struct {
    Ppu cpu;
    enum { UNUSED, CREATED, READY, WAITING, FINISHED } state;
    uint32_t id,base,size,output,region,tls;
    int priority;
    unsigned joinable,waiter;
    uint64_t result;
    uint64_t deadline;
    uint64_t bits;
    unsigned mode;
    unsigned blocked,ticket;
    unsigned repeat; uint64_t net_since; // a blocking socket call that is made again, when it began
    unsigned lane,yield; uint64_t turn_at; // host thread that runs it, its last call asked for a switch, when it ran
    uint32_t sync_at,turn;        // cellSync mutex ticket
    unsigned rejoin,rejoin_count; // mutex to reacquire after a condition wait
    Callback frames[CALLBACKS];
    unsigned depth;
} GuestThread;
typedef struct {
    EventQueue queues[QUEUES];
    EventPort ports[PORTS];
    EventFlag flags[FLAGS];
    SyncObject objects[OBJECTS];
    GuestTimer timers[TIMERS];
    Container containers[CONTAINERS];
    SharedBlock shared[SHARED];
    MemoryPool pools[POOLS];
    int music_allowed;
    uint8_t area[16];
    Window *window[16];
    HeapBlock *heap;
    unsigned heap_count,heap_capacity;
    Allocation *allocations;
    unsigned allocation_count;
    uint32_t user_used,image_used;
    unsigned serial, tickets;
    uint64_t skipped_us;
    uint64_t libc_bytes;
    struct { int ready,queues; unsigned keys; uint64_t start,blocks; AudioPort port[8]; } audio;
    PpuCache *cache;
    struct Lanes *lanes; uint64_t turn_clock; int stopping;
    GuestMap *map;
    Linker link;
    Rsx *rsx;
    uint32_t flip_handler,vblank_handler,user_handler,graphics_handler;
    uint64_t vblanks,next_vblank,last_flip;
    int rsx_blocked,wrapping;
    Interrupt interrupts[INTERRUPTS];
    unsigned interrupt_head,interrupt_count;
    Posted posted[POSTED];
    TrophyContext trophy[TROPHY_CONTEXTS]; uint8_t trophy_handle[TROPHY_CONTEXTS]; int trophies; // handle: 1 open, 2 aborted
    struct { AioJob job[32]; unsigned head,count,serial,users; } aio;
    unsigned np; // 1 sceNp, 2 sceNp2, 4 message handler
    unsigned posted_count;
    uint32_t pad_setting[7];
    unsigned pad_seen,keyboard_ready,mouse_ready,network;
    int dialog,game_checked;
    uint32_t dialog_callback,dialog_argument,dialog_type; char dialog_text[513];
    uint8_t *sfo;
    size_t sfo_size;
    uint32_t return_veneer,exit_veneer;
    uint32_t tls_address,tls_file,tls_size;
    uint32_t system_module[SYSTEM_MODULES],sysutil[4],sysutil_data[4];
    struct Net *net; struct Media *media;
    unsigned camera,gem,gem_busy; float gamma;
    struct { int open; uint32_t result; unsigned length; uint16_t text[OSK_TEXT+1]; } osk;
    uint8_t video_mode;
    const GuestIO *io;
    uint64_t (*clock)(void *);        // NULL: virtual time
    uint64_t budget,slice_base;
    int slice,unbounded;
    struct { uint32_t offset,pitch,width,height; } buffers[8];
    uint32_t current_display,io_base,io_size,pad_ready,flip_status;
    uint8_t prepared[8]; unsigned prepared_next;
    uint32_t cmd_size,io_reserved,gcm_pointer;
    GuestThread *threads;
    unsigned current,yielded,keeper; // keeper: the thread of the emulation thread, current changes while lanes call services
    unsigned active; // live RawSPU contexts
    GuestReport *report;
    ExecImage image;
    Vfs fs;
    Spu *raw[5];
    unsigned limit;
    int initialized;
    struct SpuJit *spu_jit;
    struct Crew *crew;
    struct Engine *engine;
    struct Mixer *mixer;
    Pace pace; uint64_t draw_us,draw_begin; // dynamic resolution: drawing time of this frame, start of the current stretch
    uint64_t shared_time; // guest_now for the other threads in virtual time
    struct SpuSystem *spus;
    struct Spurs *spurs[4];
    struct SaveJob save;
    void *images;
} Session;

static int spu_live(Session *);
static int media_active(Session *);
static void media_events(Session *);
static PpuStatus lv2(Ppu *);
static PpuStatus spu_slice(Session *,unsigned,int *);
static uint64_t spu_next_event(Session *);
static int crew_probe(Session *);
static uint64_t rsx_time(void *);
static uint32_t service_veneer(Ppu *,Linker *,unsigned);
static void audio_events(Session *);
static int audio_running(const Session *);
static uint64_t audio_due(const Session *);
static void rsx_events(Session *);
static int rsx_pending(Session *);
static int engine_active(Session *);
static PpuStatus engine_poll(Session *);
static int engine_active(Session *);
static void engine_hold(Session *);
static void engine_release(Session *);
static void engine_stop(Session *);
static void engine_drain(Session *);
static void engine_report(Session *);
static uint64_t engine_passes(Session *);
static uint64_t engine_methods(Session *);
static PpuStatus rsx_advance(Session *,unsigned,RsxStatus *);
static PpuStatus result(SpuStatus rc) {
    return rc==SPU_OK?PPU_OK:rc==SPU_LIMIT?PPU_BUDGET:rc==SPU_INVALID?PPU_BAD_ADDRESS:PPU_UNSUPPORTED;
}
#include "crew.inc"
#include "lanes.inc"
static void quiesce(Session *s) { lanes_hold(s); engine_hold(s); crew_hold(s); } // before guest memory goes away
static void resume(Session *s) { crew_release(s); engine_release(s); lanes_release(s); }
static PpuStatus io_locked(Ppu *cpu,uint32_t addr,int write,uint32_t *word) {
    Session *s=cpu->user;
    unsigned slot=(addr-0xe0000000u)>>20;
    if (addr<0xe0000000u || slot>=s->limit || !s->raw[slot]) return PPU_BAD_ADDRESS;
    Spu *spu=s->raw[slot];
    if (!spu->shared) return result(raw_word(spu,addr&0xfffffu,write,word));
    host_lock(spu_lock(spu),KERNEL_TAG);
    int running=raw_running(spu);
    SpuStatus rc=raw_word(spu,addr&0xfffffu,write,word);
    if (write) spu->passes=0;
    if (raw_running(spu)!=running) crew_alert(s->crew);
    host_unlock(spu_lock(spu));
    return result(rc);
}
static PpuStatus io(Ppu *cpu,uint32_t addr,int write,uint32_t *word) {
    kernel_enter(cpu->user);
    PpuStatus rc=io_locked(cpu,addr,write,word);
    kernel_leave(cpu->user,1);
    return rc;
}
static void live_report(Session *);
#include "threads.inc"
#include "memory.inc"
#include "queue.inc"
#include "events.inc"
#include "spu_threads.inc"
#include "spurs.inc"
#include "codec.h"
#include "hle.inc"
#include "display.inc"
#include "pad.inc"
#include "audio.inc"
#include "modules.inc"
#include "devices.inc"
#include "net.inc"
#include "media.inc"
#include "savedata.inc"
#include "trophy.inc"
#include "files.inc"
#include "sync_library.inc"
#include "images.inc"
#include "unicode.inc"

static PpuStatus process_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4];
    GuestReport *r=s->report;
    switch (g[11]) {
    case 1: g[3]=1; return PPU_OK;
    case 18: return reply(c,0); // started by the system, no parent process
    case 14: return reply(c,(uint32_t)a && b && !(b&~3ull) && ppu_at(c,(uint32_t)a,1)?0:E_INVAL);
    case 22: // _sys_process_exit, single process only
        r->exited=1;
        r->exit_code=(uint32_t)a;
        engine_drain(s);
        return PPU_STOP;
    case 25:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        if (a!=1) return reply(c,E_SRCH);
        ppu_write32(c,b,s->image.sdk);
        return reply(c,0);
    case 144:
        if (!pointer(c,a,4,4) || !pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,a,0);
        ppu_write32(c,b,0);
        return reply(c,0);
    case 145: {
        if (!pointer(c,a,8,8) || !pointer(c,b,8,8)) return PPU_BAD_ADDRESS;
        PlatformTime now=platform_wall_time();
        put64(c,(uint32_t)a,now.seconds);
        put64(c,(uint32_t)b,now.nanoseconds);
        return reply(c,0);
    }
    case 402: return reply(c,E_IO); // no console input is attached
    case 403: { // sys_tty_write, bounded console capture
        uint64_t len=g[5]&UINT32_MAX;
        if (a>15) return reply(c,E_INVAL);
        const uint8_t *p=ppu_at(c,b,len);
        if ((len && !p) || !pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        tty_text(s,(const char*)p,len);
        ppu_write32(c,g[6],(uint32_t)len);
        return reply(c,0);
    }
    // Runtime-internal module calls take the same path as the library functions.
    case 480: g[11]=H_SYS_PRX_LOAD_MODULE; return module_call(c,s);
    case 483: g[11]=H_SYS_PRX_UNLOAD_MODULE; return module_call(c,s);
    case 496: g[11]=H_SYS_PRX_GET_MODULE_ID_BY_NAME; return module_call(c,s);
    default: return PPU_UNSUPPORTED;
    }
}

static PpuStatus libc_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    const uint32_t dst=(uint32_t)g[3],src=(uint32_t)g[4],n=(uint32_t)g[5];
    if (!n) return reply(c,g[11]==LIBC_COMPARE?0:dst);
    uint8_t *d=ppu_at(c,dst,n),*from=g[11]==LIBC_SET?d:ppu_at(c,src,n);
    if (!dst || !d || !from) return PPU_BAD_ADDRESS;
    s->libc_bytes+=n;
    if (!s->unbounded && s->libc_bytes>256u*1024*1024) return PPU_BUDGET;
    if (g[11]==LIBC_COMPARE) {
        int v=memcmp(d,from,n);
        g[3]=(uint64_t)(int64_t)(v>0?1:v<0?-1:0);
        return PPU_OK;
    }
    if (g[11]==LIBC_SET) memset(d,src&255,n);
    else memmove(d,from,n);
    ppu_dirty(c,dst,n);
    return PPU_OK;
}

static PpuStatus library_call(Ppu *c,Session *s,unsigned id) {
#define IN(module) (id>=H_FIRST_##module && id<=H_LAST_##module)
    if ((id>=AUDIO_INIT && id<=AUDIO_ADD6) || IN(CELLAUDIO)) { mixer_lock(s); Mixer *m=s->mixer; PpuStatus rc=audio_call(c,s); if (m) host_unlock(&m->lock); return rc; }
    if (IN(PORTS)) return input_port_call(c,s);
    if (IN(CELLOSKDIALOG)) return osk_call(c,s);
    if (IN(CELLSYSUTILAVCONFEXT)) return avconf_call(c,s);
    if (IN(CELLCAMERA)) return camera_call(c,s);
    if (IN(LIBGEM)) return gem_call(c,s);
    if (IN(CELLADEC)) return adec_call(c,s);
    if (IN(LIBVDEC)) return vdec_call(c,s);
    if (IN(SYS_NET)) return net_library(c,s);
    if (id>=H_CELLKBINIT && id<=H_CELLMOUSEEND) return input_call(c,s);
    if (IN(SYS_IO)) return pad_call(c,s);
    if (id<=GCM_CALLBACK || IN(CELLGCMSYS)) {
        // Calls that change what the RSX reads stop it first.
        int stop=id==GCM_BUFFER || id==H_CELLGCMMAPEAIOADDRESS || id==H_CELLGCMMAPEAIOADDRESSWITHFLAGS || id==H_CELLGCMMAPMAINMEMORY || id==H_CELLGCMUNMAPEAIOADDRESS ||
            id==H_CELLGCMUNMAPIOADDRESS || id==H_CELLGCMSETDEFAULTCOMMANDBUFFER;
        if (stop) engine_hold(s);
        PpuStatus rc=display_call(c,s);
        if (stop) engine_release(s);
        return rc;
    }
    if (IN(CELLGAME)) return game_call(c,s);
    if (IN(CELLRTC)) return rtc_call(c,s);
    if (IN(CELLSPURS)) { crew_hold(s); PpuStatus rc=spurs_call(c,s); if (s->crew) crew_alert(s->crew); crew_release(s); return rc; }
    if (IN(CELLSYNC)) return sync_library(c,s);
    if (IN(CELLSAVEDATA)) return save_call(c,s);
    if (IN(SCENPTROPHY)) return trophy_call(c,s);
    if (IN(SCENP) || IN(SCENP2)) return np_call(c,s);
    if (IN(CELLL10N)) return text_call(c);
    if (IN(MEMPOOL)) return pool_call(c,s);
    if (IN(CELLUSERINFO) || IN(BGM)) return user_call(c,s);
    if (IN(CELLPNGDEC) || IN(CELLJPGDEC)) return picture_call(c,s);
    if (IN(CELLNETCTL)) return network_call(c,s);
    if (id>=H_CELLVIDEOOUTGETCONFIGURATION && id<=H_CELLAUDIOOUTCONFIGURE) return output_call(c,s);
    if (id>=H_CELLMSGDIALOGOPEN2 && id<=H_CELLMSGDIALOGOPENERRORCODE) return dialog_call(c,s);
    if (IN(SYS_FS)) return files_call(c,s);
    if (id==H_CELLSYSUTILCHECKCALLBACK) return sysutil_deliver(c,s);
    return runtime_call(c,s);
#undef IN
}
static PpuStatus dispatch(Ppu *cpu,Session *session) {
    GuestReport *r = session->report;
    uint64_t *g = cpu->gpr;
    if (g[11]>=PRX_TRAP && g[11]<PRX_TRAP+(uint64_t)session->link.trap_count) {
        const PrxFunction *fn=session->link.traps+(g[11]-PRX_TRAP);
        memcpy(r->missing_module,fn->module,sizeof fn->module);
        r->missing_nid=fn->nid;
        r->missing_lr=(uint32_t)cpu->lr;
        return PPU_UNSUPPORTED;
    }
    if (g[11]>=LIBC_SET && g[11]<=LIBC_COMPARE) return libc_call(cpu,session);
    if (g[11]>=GCM_INIT && g[11]<PRX_TRAP) return library_call(cpu,session,(unsigned)g[11]);
    if (g[11]==82 || g[11]==83 || (g[11]>=85 && g[11]<=87) ||
        g[11]==118 || g[11]==132 || g[11]==139) return event_call(cpu,session);
    if (g[11]>=128 && g[11]<=138) return queue_call(cpu,session);
    if ((g[11]>=70 && g[11]<=76) || (g[11]>=90 && g[11]<=94) || (g[11]>=100 && g[11]<=110) || g[11]==114 ||
        (g[11]>=120 && g[11]<=127) || g[11]==141 || g[11]==142 || g[11]==147 || g[11]==148) return sync_call(cpu,session);
    if (g[11]>=700 && g[11]<=726) return net_call(cpu,session);
    if (g[11]>=324 && g[11]<=352) return memory_call(cpu,session);
    switch (g[11]) {
    case 150: case 151: case 152: case 153: case 154: case 155: case 156: case 157: case 158: case 159: case 160: case 161: case 163:
    case 165: case 166: case 169: case 170: case 171: case 172: case 173: case 174: case 175: case 176: case 177: case 178: case 179:
    case 180: case 181: case 182: case 184: case 185: case 186: case 187: case 188: case 190: case 191: case 192: case 193: case 194:
    case 196: case 197: case 251: case 252:
        crew_hold(session);
        PpuStatus rc=spu_call(cpu,session);
        if (session->crew) crew_alert(session->crew);
        crew_release(session);
        return rc;
    case 41: case 43: case 44: case 45: case 46: case 47: case 48: case 49: case 52: case 53: case 56:
        return thread_call(cpu,session);
    case 803: case 811: case 812: case 813: case 814: case 820: case 831: case 832:
    case 801: case 802: case 804: case 805: case 806: case 807: case 808: case 809: case 818:
        return vfs_call(cpu,&session->fs);
    default: return process_call(cpu,session);
    }
}
// Every service call passes here, so the tail of the trace explains a stop.
static PpuStatus lv2(Ppu *cpu) {
    Session *s=cpu->user;
    GuestReport *r=s->report;
    // The handlers know the calling thread as s->current.
    kernel_enter(s);
    GuestThread *self=(GuestThread*)(void*)((char*)cpu-offsetof(GuestThread,cpu));
    int yielded=s->yielded;
    if (s->lanes) { s->current=(unsigned)(self-s->threads); s->yielded=0; }
    uint32_t id=(uint32_t)cpu->gpr[11];
    GuestCall *t=r->trace+(r->calls++%TRACE);
    *t=(GuestCall){id,s->threads[s->current].id,(uint32_t)cpu->lr,{(uint32_t)cpu->gpr[3],(uint32_t)cpu->gpr[4],(uint32_t)cpu->gpr[5]},0};
    r->syscall_id=cpu->gpr[11];
    PpuStatus rc=dispatch(cpu,s);
    t->result=(uint32_t)cpu->gpr[3];
    if (s->lanes) {
        self->yield=s->yielded || self->state!=READY; // a lane then comes back under the lock
        if (lane_self) s->current=s->keeper;
        if (lane_self) s->yielded=yielded;
    }
    kernel_leave(s,1);
    return rc;
}

const char *guest_run_file(const char *path, GuestReport *r) {
    return guest_run_disc(path,NULL,r);
}

const char *guest_run_disc(const char *path,const char *disc,GuestReport *r) {
    return guest_run_io(path,disc,r,NULL);
}

static uint64_t rsx_time(void *c) { Session *s=((Ppu*)c)->user; return (s->engine && !s->clock?__atomic_load_n(&s->shared_time,__ATOMIC_RELAXED):guest_now(s))*1000; }
static uint32_t service_veneer(Ppu *c,Linker *l,unsigned call) {
    uint32_t at=VENEER_BASE+l->veneers++*VENEER_BYTES;
    ppu_write32(c,at,0x39600000u|call);
    ppu_write32(c,at+4,0x44000002u);
    ppu_write32(c,at+8,0x4e800020u);
    return at;
}
// Stack image of the program arguments: argv, envp, then the strings.
static void push_arguments(Ppu *c,const char *name) {
    uint32_t sp=(uint32_t)c->gpr[1]-256,text=sp+32;
    put64(c,sp,text);
    put64(c,sp+8,0);
    put64(c,sp+16,0);
    size_t n=strlen(name);
    if (n>200) n=200;
    guest_store(c,text,name,n);
    c->gpr[1]=sp-128;
    put64(c,sp-128,0);
    c->gpr[3]=1;
    c->gpr[4]=sp;
    c->gpr[5]=sp+16;
    c->gpr[6]=0;
}

static void note_missing(Session *s) {
    GuestReport *r=s->report;
    r->missing_count=s->link.trap_count;
    for (unsigned i=0;i<s->link.trap_count && i<MISSING;i++) {
        const PrxFunction *f=s->link.traps+i;
        snprintf(r->missing[i].module,sizeof r->missing[i].module,"%.27s",f->module);
        r->missing[i].nid=f->nid; r->missing[i].level=(uint8_t)hle_level(f->module,f->nid,NULL);
    }
}
// Counters that only the engines know. Also read by the overlay between frames.
static void live_report(Session *s) {
    GuestReport *r=s->report;
    const PpuCacheStats *stats=ppu_cache_stats(s->cache);
    const PpuJitInfo *jit=ppu_cache_jit(s->cache);
    r->arena_size=(unsigned)s->map->committed; r->peak_bytes=s->map->peak;
    r->blocks=stats->decoded; r->block_hits=stats->hits; r->blocks_retired=stats->retired;
    r->jit_backend=s->io && s->io->ppu_interpreter?"blocks without translation":jit->backend; r->jit_failure=jit->failure; r->jit_result=jit->result;
    r->jit_blocks=jit->blocks; r->jit_inlined=jit->inlined; r->jit_called=jit->called; r->jit_regions=jit->regions; r->jit_region_blocks=jit->region_blocks;
    r->native_steps=stats->native;
    if (s->lanes) for (unsigned i=0;i<s->lanes->count;i++) { r->native_steps+=s->lanes->lane[i].seen.native; r->lane_steps[i+1]=s->lanes->lane[i].steps; }
    if (s->spu_jit) {
        const SpuJitInfo *sj=spu_jit_info(s->spu_jit);
        r->spu_blocks=sj->blocks; r->spu_inlined=sj->inlined; r->spu_called=sj->called;
    }
    if (s->rsx) { r->vram_bytes=s->rsx->vram_size; if (rsx_gpu_stats(s->rsx)) { static GpuStats kept; kept=*(const GpuStats*)rsx_gpu_stats(s->rsx); r->gpu_stats=&kept; } }
    engine_report(s);
    r->spu_groups_running=0;
    for (unsigned i=0;s->spus && i<GROUPS;i++) if (s->spus->group[i] && s->spus->group[i]->state==G_RUNNING) {
        ++r->spu_groups_running;
    }
}
static void thread_report(Session *s) {
    GuestReport *r=s->report;
    r->threads_alive=0; r->mfc_queued=0; r->spus_alive=0; // after everything stopped
    for (unsigned i=0;s->spus && i<GROUPS;i++) if (s->spus->group[i] && s->spus->group[i]->state==G_RUNNING)
        for (unsigned k=0;k<s->spus->group[i]->count;k++) {
            Spu *u=s->spus->group[i]->thread[k]->spu;
            r->mfc_queued+=u->queued;
            if (r->spus_alive==16) continue;
            unsigned n=r->spus_alive++;
            r->spu_state[n].id=s->spus->group[i]->thread[k]->id; r->spu_state[n].pc=u->pc; r->spu_state[n].op=u->ls[(u->pc&0x3ffff)/4]; r->spu_state[n].state=u->state; r->spu_state[n].stall=(uint32_t)u->stalled;
            r->spu_state[n].events=u->event_ack_lr|u->event_tm; r->spu_state[n].mask=u->event_mask; r->spu_state[n].reservation=u->reserved?(uint32_t)u->reservation:0;
            r->spu_state[n].mail=u->in_count|u->out_full<<8|u->intr_full<<9; r->spu_state[n].queued=u->queued;
        }
    for (unsigned i=0;i<THREADS && r->threads_alive<64;i++) {
        const GuestThread *t=s->threads+i;
        if (t->state==UNUSED) continue;
        r->thread_state[r->threads_alive].id=t->id; r->thread_state[r->threads_alive].pc=t->cpu.pc; r->thread_state[r->threads_alive].lr=(uint32_t)t->cpu.lr;
        r->thread_state[r->threads_alive].blocked=t->state==WAITING?t->blocked:0; r->thread_state[r->threads_alive].state=t->state; r->thread_state[r->threads_alive].priority=t->priority;
        ++r->threads_alive;
    }
}
const char *guest_run_io(const char *path,const char *disc,GuestReport *r,const GuestIO *io) {
    memset(r,0,sizeof *r);
    IsoExtent boot={0};
    int image=iso_name(disc) && !strncmp(path,"USRDIR/",7);
    FILE *f=image?iso_open_member(disc,path,&boot):fopen(path,"rb");
    if (!f) return "Cannot open ELF";
    const char *error="Invalid ELF size (max 64 MiB)";
    uint8_t *file=NULL;
    Session *session=NULL;
    if (!image && fseek(f,0,SEEK_END)) goto done;
    long length=image?(long)boot.size:ftell(f);
    if (length<64 || length>MAX_FILE || (!image && fseek(f,0,SEEK_SET))) goto done;
    size_t n=(size_t)length;
    error="Insufficient memory";
    file=malloc(n);
    if (!file) goto done;
    error="ELF read failed";
    if (fread(file,1,n,f)!=n) goto done;
    if (self_detect(file,n)) {
        uint8_t *elf=NULL;
        SelfStatus status=self_extract(file,n,&elf,&n);
        error=self_status(status);
        if (status!=SELF_OK) goto done;
        free(file);
        file=elf;
        r->container=1;
    }
    error="Insufficient memory";
    session=calloc(1,sizeof *session);
    if (!session) goto done;
    session->report=r;
    session->io=io;
    session->clock=io?io->clock:NULL;
    session->fs.disc=disc;
    session->budget=io && io->budget?io->budget:1000000;
    session->unbounded=io && io->unbounded;
    session->fs.unbounded=session->unbounded;
    r->spu.limit=session->unbounded?UINT64_MAX:0;
    session->video_mode=2;
    session->fs.root=io?io->storage:NULL;
    session->map=guest_map_create();
    session->cache=ppu_cache_create();
    if (session->cache && io && io->ppu_interpreter) ppu_cache_interpret(session->cache);
    session->threads=calloc(THREADS,sizeof *session->threads);
    if (!session->map || !session->cache || !session->threads ||
        !guest_map_add(session->map,VENEER_BASE,VENEER_SIZE)) goto done;
    GuestThread *main=session->threads;
    Ppu *cpu=&main->cpu;
    ppu_init(cpu,NULL,0,0);
    cpu->map=session->map;
    cpu->user=session;
    cpu->syscall_fn=lv2;
    cpu->timebase=guest_timebase;
    session->return_veneer=service_veneer(cpu,&session->link,H_CALLBACK_RETURN);
    session->exit_veneer=service_veneer(cpu,&session->link,H_THREAD_RETURN);
    ElfLayout layout={0};
    if (elf64_layout(file,n,&layout)==ELF64_OK) {
        r->image_size=layout.image_size;
        r->tls_size=layout.tls_size;
        session->link.toc=layout.toc;
    }
    error=loader_exec(cpu,file,n,&session->image,&session->link);
    r->imports=session->link.function_imports+session->link.variable_imports;
    r->deferred=session->link.trap_count;
    r->unresolved_variables=session->link.unresolved_variables;
    note_missing(session);
    for (unsigned i=0;i<session->link.import_count;i++) if (!session->link.imports[i].variable) {
        if (!r->nid) { snprintf(r->module,sizeof r->module,"%s",session->link.imports[i].module); r->nid=session->link.imports[i].nid; }
        r->hle_imports+=session->link.imports[i].resolved;
    }
    if (error) goto done;
    free(file); file=NULL;
    const ExecImage *x=&session->image;
    r->entry=x->entry;
    r->toc=x->toc;
    r->sdk=x->sdk;
    if (io && io->virtual_demos && !x->sdk) session->clock=NULL;
    session->image_used=x->committed;
    session->user_used=x->committed;
    main->state=READY;
    main->id=0x1000000u;
    main->priority=(int32_t)x->priority;
    main->size=x->stack_size;
    main->base=map_stack(session,main,main->size);
    error="Insufficient memory for the main stack";
    if (!main->base) goto done;
    cpu->pc=x->entry;
    cpu->gpr[1]=main->base+main->size-0x200;
    cpu->gpr[2]=x->toc;
    char name[160];
    snprintf(name,sizeof name,"/dev_bdvd/PS3_GAME/%s",strncmp(path,"USRDIR/",7)?"USRDIR/EBOOT.BIN":path);
    push_arguments(cpu,name);
    cpu->gpr[7]=main->id;
    cpu->gpr[8]=x->tls_address;
    cpu->gpr[9]=x->tls_file;
    cpu->gpr[10]=x->tls_size;
    cpu->gpr[11]=x->entry_descriptor;
    cpu->gpr[12]=x->malloc_page;
    // As the system does before the entry point. A program that calls sys_initialize_tls again finds it done.
    if (x->tls_size) {
        session->tls_address=x->tls_address;
        session->tls_file=x->tls_file;
        session->tls_size=x->tls_size;
        main->tls=new_tls(session);
        error="Insufficient memory for TLS";
        if (!main->tls) goto done;
        cpu->gpr[13]=main->tls+0x7030;
    }
    uint64_t (*wall)(void *)=io?io->wall?io->wall:io->clock:NULL;
    uint64_t started=wall?wall(io->user):0;
    r->started_us=started;
    lanes_start(session);
    r->status=schedule(session);
    session->stopping=1;
    lanes_stop(session);
    if (wall) r->elapsed_us=wall(io->user)-started;
    r->unresolved_variables=session->link.unresolved_variables;
    note_missing(session);
    engine_stop(session);
    mixer_stop(session);
    live_report(session);
    thread_report(session);
    if (session->rsx) {
        const RsxCounters *x=&session->rsx->counters;
        r->rsx=*x;
        r->methods=(unsigned)x->methods; r->clears=(unsigned)x->clears; r->last_method=x->last_method;
        r->triangles=(unsigned)x->triangles; r->fragments=(unsigned)x->fragments; r->vertices=(unsigned)x->vertices;
        r->indices=(unsigned)x->indices; r->texels=(unsigned)x->texels; r->clipped=x->clipped;
    }
    r->opens=session->fs.opens;
    r->bytes=session->fs.bytes;
    cpu=&session->threads[session->current].cpu;
    r->pc=cpu->pc;
    r->lr=(uint32_t)cpu->lr;
    r->ctr=(uint32_t)cpu->ctr;
    r->cr=cpu->cr;
    for (unsigned i=0;i<32;i++) r->gpr[i]=cpu->gpr[i];
    ppu_read32(cpu,cpu->pc,&r->opcode);
    error=NULL;
done:
    if (session) {
        lanes_stop(session);
        engine_stop(session);
        mixer_stop(session);
        spu_release(session);
        images_release(session);
        rsx_destroy(session->rsx);
        net_free(session); media_free(session); trophy_reset(session);
        free(session->sfo);
        for (unsigned i=0;i<QUEUES;i++) free(session->queues[i].items);
        vfs_close(&session->fs);
        loader_release(&session->link);
        ppu_cache_destroy(session->cache);
        for (unsigned i=0;i<SHARED;i++) if (!session->shared[i].window) free(session->shared[i].host);
        for (unsigned i=0;i<16;i++) if (session->window[i]) { free(session->window[i]->host); free(session->window[i]); }
        for (unsigned i=0;i<POOLS;i++) free(session->pools[i].list);
        guest_map_destroy(session->map);
        free(session->threads);
        free(session->heap);
        free(session->allocations);
        free(session);
    }
    free(file);
    fclose(f);
    return error;
}
