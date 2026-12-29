// SPDX-License-Identifier: MIT
#include "guest.h"
#include "vfs.h"
#include "iso9660.h"
#include "loader.h"
#include "ppu_jit.h"
#include "self.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

typedef struct { uint64_t word[4]; } QueueEvent;
typedef struct { unsigned id,head,count,capacity; QueueEvent *items; } EventQueue;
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
typedef struct { uint32_t id,size,align,address; } SharedBlock;
typedef struct { double pos[4],color[4],uv[4]; } Vertex;
typedef struct {
    Vertex vertices[3], assembly[4];
    unsigned odd, restart_enabled, restart_index;
    unsigned zbase,zpitch,zfunc,zwrite,ztest,zclear;
    float attr[16][4];
    float constants[32][4];
    unsigned constant,formats[16],offsets[16],base,index_base,indices,dma;
    unsigned tex[8],tex_pitch,textured,has_uv,has_color;
    unsigned blend,sf,df,mask;
    uint32_t vp[64],fp,loaded,start,count,drawing;
} Geometry;
enum { MAX_FILE=64*1024*1024, THREADS=64, CALLBACKS=8, OBJECTS=2048, QUEUES=64, PORTS=64, FLAGS=64,
       TIMERS=32, CONTAINERS=16, SHARED=64 };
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
    uint8_t area[16];
    HeapBlock *heap;
    unsigned heap_count,heap_capacity;
    Allocation *allocations;
    unsigned allocation_count;
    uint32_t user_used,image_used;
    unsigned serial, tickets;
    uint64_t skipped_us;
    Geometry geo;
    uint64_t libc_bytes;
    unsigned audio_state;
    PpuCache *cache;
    GuestMap *map;
    Linker link;
    uint8_t *vram;
    uint32_t return_veneer,exit_veneer;
    uint32_t tls_address,tls_file,tls_size;
    uint32_t system_module[32],sysutil[4];
    uint8_t video_mode;
    const GuestIO *io;
    uint64_t budget,slice_base;
    int slice,unbounded;
    struct { uint32_t offset,pitch,width,height; } buffers[8];
    uint32_t current_display,io_base,io_size,pad_ready,flip_status;
    uint32_t cursor,cmd_size,clip[2],scissor[2],pitch,offset,color,words,pixels;
    GuestThread *threads;
    unsigned current,yielded;
    unsigned active; // live RawSPU contexts
    GuestReport *report;
    ExecImage image;
    Vfs fs;
#ifdef PS3NX2_RPCS3
    RawSpu *raw[5];
    unsigned limit;
    int initialized;
#endif
} Session;

#ifdef PS3NX2_RPCS3
static PpuStatus result(int rc) {
    return rc==SPU_OK ? PPU_OK : rc==SPU_LIMIT ? PPU_BUDGET :
           rc==SPU_INVALID ? PPU_BAD_ADDRESS : PPU_UNSUPPORTED;
}
static PpuStatus io(Ppu *cpu,uint32_t addr,int write,uint32_t *word) {
    Session *s=cpu->user;
    unsigned slot=(addr-0xe0000000u)>>20;
    if (slot>=s->limit || !s->raw[slot]) return PPU_BAD_ADDRESS;
    return result(raw_word(s->raw[slot],addr&0xfffffu,write,word));
}
static PpuStatus tick(Ppu *cpu) {
    Session *s=cpu->user;
    // One quantum per live slot. The instruction budget is shared per guest.
    for (unsigned i=0;i<s->limit;i++) {
        uint32_t before=s->report->spu.put_bytes;
        int rc=raw_tick(s->raw[i]);
        if (before!=s->report->spu.put_bytes) cpu->reserved_bytes=0;
        if (rc!=SPU_OK) return result(rc);
    }
    return PPU_OK;
}
static int spu_running(Session *s) {
    for (unsigned i=0;i<s->limit;i++) if (raw_running(s->raw[i])) return 1;
    return 0;
}
#endif

#include "threads.inc"
#include "memory.inc"
#include "queue.inc"
#include "events.inc"
#include "geometry.inc"
#include "rsx.inc"
#include "display.inc"
#include "audio.inc"
#include "hle.inc"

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
        struct timespec now={0};
        timespec_get(&now,TIME_UTC);
        put64(c,(uint32_t)a,(uint64_t)now.tv_sec);
        put64(c,(uint32_t)b,(uint64_t)now.tv_nsec);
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
    if (g[11]>=H_CALLBACK_RETURN && g[11]<PRX_TRAP) return runtime_call(cpu,session);
    if (g[11]>=AUDIO_INIT && g[11]<=AUDIO_ADD6) return audio_call(cpu,session);
    if ((g[11]>=GCM_INIT && g[11]<=PAD_END) || (g[11]>=PAD_INFO2 && g[11]<=GCM_CURRENT)) return display_call(cpu,session);
    if (g[11]==82 || g[11]==83 || (g[11]>=85 && g[11]<=87) ||
        g[11]==118 || g[11]==132 || g[11]==139) return event_call(cpu,session);
    if (g[11]>=128 && g[11]<=138) return queue_call(cpu,session);
    if ((g[11]>=70 && g[11]<=76) || (g[11]>=90 && g[11]<=94) || (g[11]>=100 && g[11]<=110) || g[11]==114 ||
        (g[11]>=120 && g[11]<=127) || g[11]==141 || g[11]==142 || g[11]==147 || g[11]==148) return sync_call(cpu,session);
    if (g[11]>=324 && g[11]<=352) return memory_call(cpu,session);
    switch (g[11]) {
#ifdef PS3NX2_RPCS3
    case 169:
        if (g[4]>5 || g[3]>6 || session->active) return PPU_UNSUPPORTED;
        session->limit=(unsigned)g[4];
        session->initialized=1;
        return reply(cpu,0);
    case 160: {
        if (!session->initialized || g[4]) return PPU_UNSUPPORTED;
        if (!pointer(cpu,g[3],4,4)) return PPU_BAD_ADDRESS;
        unsigned slot=0;
        while (slot<session->limit && session->raw[slot]) ++slot;
        if (slot==session->limit) return reply(cpu,E_AGAIN);
        session->raw[slot]=raw_attach(cpu,&r->spu);
        if (!session->raw[slot]) return reply(cpu,E_NOMEM);
        ++session->active;
        ppu_write32(cpu,g[3],slot);
        cpu->io=io;
        return reply(cpu,0);
    }
    case 161:
        if (g[3]>=session->limit || !session->raw[g[3]]) return reply(cpu,E_SRCH);
        raw_destroy(session->raw[g[3]]);
        session->raw[g[3]]=NULL;
        --session->active;
        return reply(cpu,0);
#endif
    case 41: case 43: case 44: case 45: case 46: case 47: case 48: case 49: case 52: case 53: case 56:
        return thread_call(cpu,session);
    case 801: case 802: case 804: case 805: case 806: case 807: case 808: case 809: case 818:
        return vfs_call(cpu,&session->fs);
    default: return process_call(cpu,session);
    }
}
// Every service call passes here, so the tail of the trace explains a stop.
static PpuStatus lv2(Ppu *cpu) {
    Session *s=cpu->user;
    GuestReport *r=s->report;
    uint32_t id=(uint32_t)cpu->gpr[11];
    GuestCall *t=r->trace+(r->calls++%TRACE);
    *t=(GuestCall){id,s->threads[s->current].id,(uint32_t)cpu->lr,{(uint32_t)cpu->gpr[3],(uint32_t)cpu->gpr[4],(uint32_t)cpu->gpr[5]},0};
    r->syscall_id=cpu->gpr[11];
    PpuStatus rc=dispatch(cpu,s);
    t->result=(uint32_t)cpu->gpr[3];
    return rc;
}

const char *guest_run_file(const char *path, GuestReport *r) {
    return guest_run_disc(path,NULL,r);
}

const char *guest_run_disc(const char *path,const char *disc,GuestReport *r) {
    return guest_run_io(path,disc,r,NULL);
}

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
    session->fs.disc=disc;
    session->budget=io && io->budget?io->budget:1000000;
    session->unbounded=io && io->unbounded;
    session->fs.unbounded=session->unbounded;
    r->spu.limit=session->unbounded?UINT32_MAX:0;
    session->video_mode=2;
    session->geo.mask=0x01010101;
    session->geo.sf=0x00010001;
    session->map=guest_map_create();
    session->cache=ppu_cache_create();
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
    // Programs with the standard startup code call sys_initialize_tls themselves.
    int own=0;
    for (unsigned i=0;i<session->link.import_count;i++) own|=session->link.imports[i].nid==0x744680a2u;
    if (x->tls_size && !own) {
        session->tls_address=x->tls_address;
        session->tls_file=x->tls_file;
        session->tls_size=x->tls_size;
        main->tls=new_tls(session);
        error="Insufficient memory for TLS";
        if (!main->tls) goto done;
        cpu->gpr[13]=main->tls+0x7030;
    }
    r->status=schedule(session);
    r->arena_size=(unsigned)session->map->committed;
    r->unresolved_variables=session->link.unresolved_variables;
    const PpuCacheStats *stats=ppu_cache_stats(session->cache);
    const PpuJitInfo *jit=ppu_cache_jit(session->cache);
    r->blocks=stats->decoded;
    r->block_hits=stats->hits;
    r->blocks_retired=stats->retired;
    r->jit_backend=jit->backend;
    r->jit_failure=jit->failure;
    r->jit_result=jit->result;
    r->jit_blocks=jit->blocks;
    r->jit_inlined=jit->inlined;
    r->jit_called=jit->called;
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
#ifdef PS3NX2_RPCS3
        for (unsigned i=0;i<session->limit;i++) raw_destroy(session->raw[i]);
#endif
        for (unsigned i=0;i<QUEUES;i++) free(session->queues[i].items);
        vfs_close(&session->fs);
        loader_release(&session->link);
        ppu_cache_destroy(session->cache);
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
