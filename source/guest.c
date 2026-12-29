// SPDX-License-Identifier: MIT
#include "guest.h"
#include "vfs.h"
#include "iso9660.h"
#include "elf64.h"
#include <stdio.h>
#include <math.h>
#include "ppu_jit.inc"
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t word[4]; } QueueEvent;
typedef struct { unsigned id,head,count,capacity; QueueEvent *items; } EventQueue;
typedef struct { unsigned id,queue; uint64_t name; } EventPort;
typedef struct { unsigned id,single; uint64_t pattern; } EventFlag;
typedef struct { unsigned id,mutex,recursive,owner,count,max; } SyncObject;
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
enum { RAM = 32*1024*1024, STACK = 1024*1024, MAX_FILE = 16*1024*1024 };

_Static_assert(RAM-STACK==ELF_IMAGE_MIN,"guest image size mismatch");

enum { PAGE=65536, PAGES=256, HEAP=PAGE*PAGES };
enum { THREADS=8, WORK_STACK=256*1024, CONTEXT=RAM+HEAP+(THREADS-1)*WORK_STACK,
       VIDEO=50*1024*1024, VRAM=8*1024*1024, TOTAL=VIDEO+VRAM };
typedef struct {
    Ppu cpu;
    enum { UNUSED, CREATED, READY, WAITING, FINISHED } state;
    uint32_t id,base,size,output;
    unsigned joinable,waiter;
    uint64_t result;
    uint64_t deadline;
    uint64_t bits;
    unsigned mode;
    unsigned blocked,ticket;
} GuestThread;
typedef struct {
    uint32_t extra; // displacement of all runtime regions above the image
    EventQueue queues[8];
    EventPort ports[16];
    EventFlag flags[16];
    SyncObject objects[32];
    unsigned serial, tickets;
    uint64_t skipped_us;
    Geometry geo;
    unsigned libc_bytes;
    unsigned audio_state;
    NativeCache cache;
    PrxDeferred *deferred;
    const GuestIO *io;
    struct { uint32_t offset,pitch,width,height; } buffers[8];
    uint32_t current_display,io_base,io_size,pad_ready,flip_status;
    uint32_t cursor,cmd_size,clip[2],scissor[2],pitch,offset,color,words,pixels;
    GuestThread *threads;
    unsigned current,yielded;
    GuestReport *report;
    Vfs fs;
#ifdef PS3NX2_RPCS3
    RawSpu *raw[5];
    unsigned limit, active;
    int initialized;
#endif
    uint16_t blocks[PAGES];
} Session;

// One fixed user arena. Allocation ownership is tracked in 64 KiB units.
static PpuStatus memory_call(Ppu *cpu, Session *session) {
    uint64_t *g=cpu->gpr;
    const uint32_t heap_base=RAM+session->extra;
    uint16_t *blocks=session->blocks;
    uint64_t arg=g[3];
    g[3]=0x80010002u; // CELL_EINVAL
    if (g[11]==352) {
        uint32_t available=0;
        for (unsigned i=0;i<PAGES;i++) if (!blocks[i]) available+=PAGE;
        if ((arg&3) || arg>cpu->size-8) return PPU_BAD_ADDRESS;
        ppu_write32(cpu,arg,HEAP);
        ppu_write32(cpu,arg+4,available);
    } else if (g[11]==349) {
        if (arg<heap_base || arg>=heap_base+HEAP || arg%PAGE) return PPU_OK;
        unsigned i=(unsigned)(arg-heap_base)/PAGE, count=blocks[i];
        if (!count || count==UINT16_MAX) return PPU_OK;
        memset(blocks+i,0,count*sizeof(*blocks));
    } else {
        unsigned stride=g[4]==0x400 ? 16 : g[4]==0x200 ? 1 : 0;
        if (!stride || !arg || arg%(stride*PAGE)) return PPU_OK;
        if ((g[5]&3) || g[5]>cpu->size-4) return PPU_BAD_ADDRESS;
        g[3]=0x80010004u; // CELL_ENOMEM
        if (arg>HEAP) return PPU_OK;
        unsigned count=(unsigned)arg/PAGE;
        for (unsigned i=0;i+count<=PAGES;i+=stride) {
            unsigned j=0;
            while (j<count && !blocks[i+j]) ++j;
            if (j!=count) continue;
            uint32_t addr=heap_base+i*PAGE;
            memset(cpu->memory+addr,0,(size_t)arg);
            memset(blocks+i,0xff,count*sizeof(*blocks));
            blocks[i]=(uint16_t)count;
            ppu_write32(cpu,g[5],addr);
            g[3]=0;
            break;
        }
        return PPU_OK;
    }
    g[3]=0;
    return PPU_OK;
}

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
#endif

#include "threads.inc"
#include "queue.inc"
#include "events.inc"
#include "geometry.inc"
#include "rsx.inc"
#include "display.inc"
#include "audio.inc"

static PpuStatus lv2(Ppu *cpu) {
    Session *session = cpu->user;
    GuestReport *r = session->report;
    uint64_t *g = cpu->gpr;
    r->syscall_id = g[11];
    if (g[11]>=PRX_TRAP && g[11]<PRX_TRAP+r->deferred) {
        const PrxFunction *fn=session->deferred->functions+(g[11]-PRX_TRAP);
        memcpy(r->missing_module,fn->module,sizeof r->missing_module);
        r->missing_nid=fn->nid;
        r->missing_lr=(uint32_t)cpu->lr;
        return PPU_UNSUPPORTED;
    }
    if (g[11]>=LIBC_SET && g[11]<=LIBC_COMPARE) {
        const uint32_t dst=(uint32_t)g[3],src=(uint32_t)g[4],n=(uint32_t)g[5];
        if (!n) return reply(cpu,g[11]==LIBC_COMPARE?0:dst);
        if (n>cpu->size || !pointer(cpu,dst,n,1) ||
            (g[11]!=LIBC_SET && !pointer(cpu,src,n,1))) return PPU_BAD_ADDRESS;
        if (n>256u*1024*1024-session->libc_bytes) return PPU_BUDGET;
        session->libc_bytes+=n;
        uint8_t *d=cpu->memory+dst;
        if (g[11]==LIBC_SET) memset(d,src&255,n);
        else if (g[11]==LIBC_COMPARE) return reply(cpu,(uint32_t)memcmp(d,cpu->memory+src,n));
        else memmove(d,cpu->memory+src,n);
        return reply(cpu,dst);
    }
    if (g[11]>=AUDIO_INIT && g[11]<=AUDIO_ADD6) return audio_call(cpu,session);
    if ((g[11]>=GCM_INIT && g[11]<=PAD_END) || (g[11]>=PAD_INFO2 && g[11]<=GCM_CURRENT)) return display_call(cpu,session);
    if (g[11]==82 || g[11]==83 || (g[11]>=85 && g[11]<=87) ||
        g[11]==118 || g[11]==132 || g[11]==139) return event_call(cpu,session);
    if (g[11]>=128 && g[11]<=138) return queue_call(cpu,session);
    if ((g[11]>=90 && g[11]<=94) || (g[11]>=100 && g[11]<=104) ||
        g[11]==114 || g[11]==141 || g[11]==142 || g[11]==147) return sync_call(cpu,session);
    switch (g[11]) {
#ifdef PS3NX2_RPCS3
    case 169:
        if (g[4]>5 || g[3]>6 || session->active) return PPU_UNSUPPORTED;
        session->limit=(unsigned)g[4];
        session->initialized=1; g[3]=0; return PPU_OK;
    case 160: {
        if (!session->initialized || g[4]) return PPU_UNSUPPORTED;
        if (g[3]>cpu->size-4 || (g[3]&3)) return PPU_BAD_ADDRESS;
        unsigned slot=0;
        while (slot<session->limit && session->raw[slot]) ++slot;
        if (slot==session->limit) { g[3]=0x80010001u; return PPU_OK; }
        session->raw[slot]=raw_create(cpu->memory,cpu->size,&r->spu);
        if (!session->raw[slot]) { g[3]=0x80010004u; return PPU_OK; }
        ++session->active;
        ppu_write32(cpu,g[3],slot);
        cpu->io=io; cpu->tick=tick;
        g[3]=0; return PPU_OK;
    }
    case 161:
        if (g[3]>=session->limit || !session->raw[g[3]]) {
            g[3]=0x80010005u; return PPU_OK;
        }
        raw_destroy(session->raw[g[3]]);
        session->raw[g[3]]=NULL;
        if (!--session->active) { cpu->io=NULL; cpu->tick=NULL; }
        g[3]=0; return PPU_OK;
#endif
    case 41: case 43: case 44: case 45: case 46: case 49: case 52: case 53:
        return thread_call(cpu,session);
    case 801: case 802: case 804: case 808: case 809: case 818: return vfs_call(cpu,&session->fs);
    case 1: g[3]=1; return PPU_OK;
    case 348: case 349: case 352: return memory_call(cpu,session);
    case 22: // _sys_process_exit, single process only
        r->exited = 1;
        r->exit_code = (uint32_t)g[3];
        return PPU_STOP;
    case 403: { // sys_tty_write, bounded console capture
        uint64_t addr = g[4], len = g[5], written = g[6];
        if (g[3] > 15) return PPU_UNSUPPORTED;
        if (addr > cpu->size || len > cpu->size-addr ||
            written > cpu->size-4 || (written & 3)) return PPU_BAD_ADDRESS;
        size_t room = sizeof(r->tty)-1-r->length;
        for (size_t i=0; i<len && i<room; ++i) {
            unsigned c = cpu->memory[addr+i];
            r->tty[r->length++] = (c=='\n' || (c>=32 && c<127)) ? (char)c : '.';
        }
        r->tty[r->length] = 0;
        ppu_write32(cpu, written, (uint32_t)len);
        g[3] = 0;
        return PPU_OK;
    }
    default: return PPU_UNSUPPORTED;
    }
}

const char *guest_run_file(const char *path, GuestReport *r) {
    return guest_run_disc(path,NULL,r);
}

const char *guest_run_disc(const char *path,const char *disc,GuestReport *r) {
    return guest_run_io(path,disc,r,NULL);
}

const char *guest_run_io(const char *path,const char *disc,GuestReport *r,const GuestIO *io) {
    memset(r,0,sizeof *r);
    IsoExtent boot={0};
    int image=iso_name(disc);
    FILE *f=image?iso_open_member(disc,path,&boot):fopen(path,"rb");
    if (!f) return "Cannot open ELF";
    const char *error = "Invalid ELF size (max 16 MiB)";
    PrxDeferred *deferred=NULL;
    uint8_t *file = NULL, *ram = NULL;
    if (!image && fseek(f,0,SEEK_END)) goto done;
    long n=image?(long)boot.size:ftell(f);
    if (n<64 || n>MAX_FILE || (!image && fseek(f,0,SEEK_SET))) goto done;
    error = "Insufficient memory";
    file = malloc((size_t)n);
    if (!file) goto done;
    error = "ELF read failed";
    if (fread(file,1,(size_t)n,f)!=(size_t)n) goto done;
    ElfLayout layout={0};
    Elf64Status load=elf64_layout(file,(size_t)n,&layout);
    unsigned extra=0;
    if (load==ELF64_OK) {
        extra=layout.image_size-ELF_IMAGE_MIN;
        r->image_size=layout.image_size;
        r->arena_size=TOTAL+extra;
        r->tls_size=layout.tls_size;
        ram=calloc(1,r->arena_size);
        if (!ram) { error="Insufficient memory for guest arena"; goto done; }
        load=elf64_load_guest(file,(size_t)n,ram,layout.image_size,&r->entry,&r->toc);
    }
    if (load != ELF64_OK) {
        error = load == ELF64_RANGE ? "Segment or entry outside guest memory" :
                load == ELF64_FORMAT ? "Bad PPC64 ELF or entry descriptor" :
                "Requires static PPC64 ELF (no SELF or dynamic imports)";
        goto done;
    }
    if(!elf64_imports(file,(size_t)n,ram,layout.image_size,&r->imports,r->module,&r->nid)) {
        error="Invalid PRX import table"; goto done;
    }
    if (r->imports) {
        deferred=calloc(1,sizeof *deferred);
        if (!deferred) { error="Insufficient PRX memory"; goto done; }
        if (!elf64_link_guest(file,(size_t)n,ram,layout.image_size+4096,r->toc,deferred)) {
            error="Invalid or unsupported PRX bindings"; goto done;
        }
        r->deferred=deferred->count;
    }
    // OPD veneers occupy the first page after the image. Keep the main
    // thread TLS template separate from both those veneers and its stack.
    uint32_t tls_base=layout.image_size+65536;
    if (layout.tls_size) memcpy(ram+tls_base,file+layout.tls_offset,layout.tls_file);
    free(file); file = NULL;
    GuestThread *threads=calloc(THREADS,sizeof *threads);
    if (!threads) { error="Insufficient thread memory"; goto done; }
    Session session = {.deferred=deferred,.extra=extra,.io=io,.threads=threads,.report=r,.fs={.disc=disc}};
    session.geo.mask=0x01010101;
    session.geo.sf=0x00010001;
    threads[0].state=READY;
    threads[0].id=0x1000000u;
    threads[0].base=layout.tls_size?tls_base+((layout.tls_size+4095)&~4095u):layout.image_size+4096;
    threads[0].size=RAM+extra-threads[0].base;
    Ppu *cpu=&threads[0].cpu;
    ppu_init(cpu,ram,r->arena_size,r->entry);
    cpu->gpr[1]=RAM+extra-0x200;
    if (layout.tls_size) cpu->gpr[13]=tls_base+0x7000;
    cpu->gpr[2]=r->toc;
    cpu->syscall_fn=lv2;
    cpu->user=&session;
    r->status=schedule(&session);
    for (unsigned i=0;i<session.cache.used;i++) if (session.cache.blocks[i].run) ++r->jit_blocks;
    r->decoded_hits=session.cache.hits;
    r->decoded_transfers=session.cache.transfers;
    r->decoded_branches=session.cache.branches;
    r->decoded_steps=session.cache.decoded_steps;
    r->jit_steps-=r->decoded_steps;
    r->jit_backend=JIT_BACKEND;
    r->jit_failure=session.cache.failure;
    r->jit_result=session.cache.result;
    r->jit_pc=session.cache.failed_pc;
    r->jit_candidates=session.cache.candidates;
    release_cache(&session.cache);
#ifdef PS3NX2_RPCS3
    for (unsigned i=0;i<session.limit;i++) raw_destroy(session.raw[i]);
#endif
    for (unsigned i=0;i<8;i++) free(session.queues[i].items);
    vfs_close(&session.fs);
    r->opens=session.fs.opens; r->bytes=session.fs.bytes;
    cpu=&threads[session.current].cpu;
    r->pc=cpu->pc;
    ppu_read32(cpu,cpu->pc,&r->opcode);
    free(threads);
    error = NULL;
done:
    free(deferred); free(file); free(ram); fclose(f);
    return error;
}
