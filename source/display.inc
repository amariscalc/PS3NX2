// SPDX-License-Identifier: MIT
// libgcm services, display scanout, RSX scheduling and graphics callbacks.
// The 64 KiB CONTEXT region holds the command context, the FIFO registers, the
// label and report areas and the I/O offset tables.
enum { GCM_CONTROL=CONTEXT+0x40, GCM_CALLBACK_OPD=CONTEXT+0x60, GCM_LABELS=CONTEXT+0x1000, GCM_REPORTS=GCM_LABELS+0x1400,
       GCM_IO_TABLE=CONTEXT+0xc000, GCM_EA_TABLE=CONTEXT+0xd800 };
#define GCM_FAILURE 0x802100ffu
#define GCM_INVALID_VALUE 0x80210003u
#define GCM_ALIGNMENT 0x80210004u
static void put16g(Ppu *c,uint32_t a,uint32_t v) { uint8_t *p=ppu_at(c,a,2); if (p) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; ppu_dirty(c,a,2); } }

// Runs guest callbacks on a hidden PPU thread, one at a time and in order.
static void raise_interrupt(Session *s,uint32_t opd,uint32_t argument) {
    if (!opd) return;
    if (s->interrupt_count==INTERRUPTS) { ++s->report->lost_interrupts; return; }
    s->interrupts[(s->interrupt_head+s->interrupt_count++)%INTERRUPTS]=(Interrupt){opd,argument};
}
static void start_interrupt(Ppu *c,Session *s) {
    if (!s->interrupt_count) return;
    GuestThread *t=NULL;
    for (unsigned i=1;i<THREADS;i++) if (s->threads[i].id==INTERRUPT_THREAD && s->threads[i].state!=UNUSED) t=s->threads+i;
    if (t && (t->state!=FINISHED || t->lane)) return; // still busy with the previous one
    uint32_t opd=s->interrupts[s->interrupt_head].opd,argument=s->interrupts[s->interrupt_head].argument;
    if (!t) {
        uint32_t tls=new_tls(s);
        if (create_thread(c,s,opd,tls?tls+0x7030:0,argument,0,0,65536,0,&t)) return;
        --s->report->workers;
        t->id=INTERRUPT_THREAD; t->tls=tls;
    }
    s->interrupt_head=(s->interrupt_head+1)%INTERRUPTS;
    --s->interrupt_count;
    t->cpu.pc=get32(c,opd);
    t->cpu.gpr[2]=get32(c,(uint64_t)opd+4);
    t->cpu.gpr[3]=argument;
    t->cpu.gpr[1]=t->base+t->size-512;
    t->cpu.lr=s->exit_veneer;
    t->state=READY;
}

static int show_buffer(Session *,unsigned);
static PpuStatus flip(Session *s,unsigned id) {
    GuestReport *r=s->report;
    if (id>=8 || !s->buffers[id].width) return PPU_UNSUPPORTED;
    if (!s->unbounded && r->frames>=600) return PPU_BUDGET;
    live_report(s);
    r->rsx=s->rsx->counters;
    r->width=s->buffers[id].width;
    r->height=s->buffers[id].height;
    if (!show_buffer(s,id)) { r->cancelled=1; return PPU_STOP; }
    s->current_display=id;
    ++r->frames;
    s->flip_status=0;
    s->last_flip=guest_now(s);
    raise_interrupt(s,s->flip_handler,1);
    return PPU_OK;
}
static PpuStatus rsx_result(Session *s,RsxStatus rc) {
    s->report->rsx=s->rsx->counters;
    switch (rc) {
    case RSX_OK: case RSX_IDLE: case RSX_WAIT: return PPU_OK;
    case RSX_FAULT: case RSX_STARVED:
        snprintf(s->report->rsx_error,sizeof s->report->rsx_error,"%s, GET %08X, method %04X",rc==RSX_FAULT?"address outside the memory the RSX can see":"packet longer than the FIFO",(unsigned)s->rsx->get,(unsigned)s->rsx->counters.last_method);
        return PPU_BAD_ADDRESS;
    case RSX_LIMIT: return PPU_BUDGET;
    default:
        snprintf(s->report->rsx_error,sizeof s->report->rsx_error,"%s",s->rsx->error);
        memcpy(s->report->rsx_words,s->rsx->error_words,sizeof s->report->rsx_words);
        return PPU_UNSUPPORTED;
    }
}
// Executes FIFO commands up to PUT. *last tells why the RSX stopped.
static PpuStatus rsx_advance(Session *s,unsigned budget,RsxStatus *last) {
    Rsx *x=s->rsx;
    Ppu *c=&s->threads[0].cpu;
    RsxStatus rc;
    x->put=get32(c,GCM_CONTROL);
    for (;;) {
        if (s->io && s->io->gpu_fps) s->draw_begin=platform_microseconds();
        rc=rsx_run(x,budget);
        if (s->io && s->io->gpu_fps && rc!=RSX_FLIP) s->draw_us+=platform_microseconds()-s->draw_begin;
        ppu_write32(c,GCM_CONTROL+4,x->get);
        ppu_write32(c,GCM_CONTROL+8,x->ref);
        if (rc==RSX_FLIP) { PpuStatus f=flip(s,x->flip_buffer&7); if (f) return f; continue; }
        if (rc==RSX_USER) { raise_interrupt(s,s->user_handler,x->user_argument); continue; }
        break;
    }
    s->rsx_blocked=rc==RSX_WAIT;
    if (last) *last=rc;
    if (rc==RSX_STARVED) return PPU_OK; // the title may still be writing this packet
    return rsx_result(s,rc);
}
#include "engine.inc"
static int rsx_pending(Session *s) { return !s->engine && s->rsx && s->io_size && !s->rsx_blocked && get32(&s->threads[0].cpu,GCM_CONTROL)!=s->rsx->get; }
// Vertical blank and deferred callbacks. Called between thread slices.
static void rsx_events(Session *s) {
    media_events(s);
    Ppu *c=&s->threads[s->current].cpu;
    if (s->io_size) {
        uint64_t now=guest_now(s);
        if (!s->next_vblank) s->next_vblank=now+16683;
        if (now>=s->next_vblank) {
            uint64_t n=(now-s->next_vblank)/16683+1;
            s->vblanks+=n; s->next_vblank+=n*16683;
            raise_interrupt(s,s->vblank_handler,1);
        }
    }
    start_interrupt(c,s);
}
static int io_map(Ppu *c,Session *s,uint32_t ea,uint32_t io,uint32_t size) {
    if (!size || (ea|io|size)&0xfffff || io>=(uint32_t)RSX_IO_PAGES<<20 || size>((uint32_t)RSX_IO_PAGES<<20)-io) return 0;
    for (uint32_t i=0;i<size>>20;i++) {
        s->rsx->io[(io>>20)+i]=(uint16_t)((ea>>20)+i+1);
        if ((ea>>20)+i<0xc00) put16g(c,GCM_IO_TABLE+2*((ea>>20)+i),(io>>20)+i);
        if ((io>>20)+i<0x200) put16g(c,GCM_EA_TABLE+2*((io>>20)+i),(ea>>20)+i);
    }
    return 1;
}
static void io_unmap(Ppu *c,Session *s,unsigned page) {
    unsigned ea=s->rsx->io[page];
    s->rsx->io[page]=0;
    if (ea && ea-1<0xc00) put16g(c,GCM_IO_TABLE+2*(ea-1),0xffff);
    if (page<0x200) put16g(c,GCM_EA_TABLE+2*page,0xffff);
}
static int to_offset(Session *s,uint32_t a,uint32_t *offset) {
    if (a>=VIDEO && a-VIDEO<s->rsx->vram_size) { *offset=a-VIDEO; return 1; }
    for (unsigned i=0;i<RSX_IO_PAGES;i++) if (s->rsx->io[i] && (unsigned)(s->rsx->io[i]-1)==a>>20) { *offset=i<<20|(a&0xfffff); return 1; }
    return 0;
}
static PpuStatus gcm_init(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4]; // context pointer, command size, I/O size, I/O address
    if (s->io_size || b<4096 || b>g[5] || !g[6] || (g[6]&4095)) return PPU_UNSUPPORTED;
    if (!pointer(c,a,4,4) || !pointer(c,g[6],g[5],4096)) return PPU_BAD_ADDRESS;
    uint32_t size=s->io && s->io->vram?s->io->vram&~65535u:VRAM;
    s->rsx=rsx_create();
    // Local memory is committed only by programs that draw.
    uint8_t *vram=s->rsx?guest_map_add(s->map,VIDEO,size):NULL;
    if (!vram || !guest_map_add(s->map,CONTEXT,65536)) return reply(c,GCM_FAILURE);
    Rsx *x=s->rsx;
    x->vram=vram; x->vram_size=size; x->map=s->map; x->cpu=c; x->label=GCM_LABELS;
    x->cpu=&s->threads[0].cpu;
    x->work_limit=s->unbounded?0:64000000;
    x->user=c; x->timestamp=rsx_time;
    if (s->io && s->io->gpu) s->report->gpu=rsx_gpu_attach(x,s->io->gpu(),s->io->gpu_scale?s->io->gpu_scale:100);
    if (s->io && s->io->frame) rsx_gpu_direct(x,1);
    s->report->graphics=x->backend->name;
    s->io_base=(uint32_t)g[6];
    s->io_size=(uint32_t)g[5];
    s->cmd_size=(uint32_t)b;
    for (unsigned i=0;i<0xc00;i++) put16g(c,GCM_IO_TABLE+2*i,0xffff);
    for (unsigned i=0;i<0x200;i++) put16g(c,GCM_EA_TABLE+2*i,0xffff);
    if (s->io_base&0xfffff || s->io_size&0xfffff) {
        // Smaller windows are not something libgcm accepts, small test programs use them.
        if (s->io_base&0xfffff) return reply(c,GCM_FAILURE);
        io_map(c,s,s->io_base,0,(s->io_size+0xfffff)&~0xfffffu);
    } else io_map(c,s,s->io_base,0,s->io_size);
    ppu_write32(c,GCM_CALLBACK_OPD,service_veneer(c,&s->link,GCM_CALLBACK));
    ppu_write32(c,GCM_CALLBACK_OPD+4,0);
    ppu_write32(c,CONTEXT,s->io_base);
    ppu_write32(c,CONTEXT+4,s->io_base+(uint32_t)b-4);
    ppu_write32(c,CONTEXT+8,s->io_base);
    ppu_write32(c,CONTEXT+12,GCM_CALLBACK_OPD);
    ppu_write32(c,GCM_CONTROL,0); ppu_write32(c,GCM_CONTROL+4,0); ppu_write32(c,GCM_CONTROL+8,0xffffffff);
    for (unsigned i=0;i<2048;i++) { put64(c,GCM_REPORTS+16*i,UINT64_MAX); ppu_write32(c,GCM_REPORTS+16*i+8,0); ppu_write32(c,GCM_REPORTS+16*i+12,0xffffffff); }
    s->flip_status=1;
    ppu_write32(c,a,CONTEXT);
    s->gcm_pointer=(uint32_t)a;
    engine_start(s);
    return reply(c,0);
}
static uint32_t gcm_append(Ppu *c,uint32_t context,uint32_t method,uint32_t value) {
    uint32_t at=get32(c,(uint64_t)context+8);
    if (ppu_write32(c,at,1u<<18|method) || ppu_write32(c,at+4,value)) return 0;
    ppu_write32(c,context+8,at+8);
    return at+8;
}
static PpuStatus pad_call(Ppu *,Session *);
static PpuStatus display_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint64_t a=g[3],b=g[4];
    unsigned id=(unsigned)g[11];
    if (id==PAD_INIT || id==PAD_READ || id==PAD_END || id==PAD_INFO2) return pad_call(c,s);
    if (id==GCM_INIT) return gcm_init(c,s);
    if (id==H_CELLGCMGETTILEDPITCHSIZE) {
        static const uint32_t pitches[]={0,0x200,0x300,0x400,0x500,0x600,0x700,0x800,0xa00,0xc00,0xd00,0xe00,0x1000,0x1400,0x1800,0x1a00,0x1c00,0x2000,0x2800,0x3000,0x3400,0x3800,
            0x4000,0x5000,0x6000,0x6800,0x7000,0x8000,0xa000,0xc000,0xd000,0xe000,0x10000};
        uint32_t v=0;
        for (unsigned i=0;i+1<sizeof pitches/sizeof *pitches;i++) if (pitches[i]<(uint32_t)a && (uint32_t)a<=pitches[i+1]) v=pitches[i+1];
        g[3]=v; return PPU_OK;
    }
    if (id==H_CELLGCMSETDEBUGOUTPUTLEVEL) return PPU_OK;
    if (id==H_CELLGCMGETMAXIOMAPSIZE) { g[3]=(256u<<20)-s->io_reserved; return PPU_OK; }
    if (id==H_CELLGCMINITDEFAULTFIFOMODE || id==H_CELLGCMSETDEFAULTFIFOSIZE || id==H_CELLGCMTERMINATE || id==H_CELLGCMSORTREMAPEAIOADDRESS || id==H_CELLGCMGETCURRENTFIELD) return reply(c,0);
    if (id==H_CELLGCMRESERVEIOMAPSIZE || id==H_CELLGCMUNRESERVEIOMAPSIZE) {
        int give=id==H_CELLGCMUNRESERVEIOMAPSIZE;
        if ((uint32_t)a&0xfffff) return reply(c,GCM_ALIGNMENT);
        if ((uint32_t)a>(give?s->io_reserved:(256u<<20)-s->io_reserved)) return reply(c,GCM_INVALID_VALUE);
        s->io_reserved+=give?-(uint32_t)a:(uint32_t)a;
        return reply(c,0);
    }
    if (!s->io_size) return PPU_UNSUPPORTED;
    Rsx *x=s->rsx;
    uint32_t v;
    switch (id) {
    case GCM_TO_OFFSET:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        if (!to_offset(s,(uint32_t)a,&v)) return reply(c,GCM_FAILURE);
        ppu_write32(c,b,v);
        return reply(c,0);
    case GCM_TO_ADDRESS:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        v=a>>32?0:rsx_io_address(x,(uint32_t)a);
        if (!v) return reply(c,GCM_FAILURE);
        ppu_write32(c,b,v);
        return reply(c,0);
    case GCM_CURRENT:
        if (!pointer(c,a,1,1)) return PPU_BAD_ADDRESS;
        *ppu_at(c,a,1)=(uint8_t)s->current_display;
        return reply(c,0);
    case GCM_CONFIG: {
        if (!pointer(c,a,24,4)) return PPU_BAD_ADDRESS;
        const uint32_t words[]={VIDEO,s->io_base,x->vram_size,s->io_size,650000000,500000000};
        for (unsigned i=0;i<6;i++) ppu_write32(c,a+4*i,words[i]);
        return reply(c,0);
    }
    case GCM_BUFFER:
        if (a>=8 || !g[6] || g[6]>1920 || !g[7] || g[7]>1080 || g[5]<4*g[6] || g[5]>x->vram_size || ((b|g[5])&3) || b>=x->vram_size ||
            (g[7]-1)*g[5]+4*g[6]>x->vram_size-b) return PPU_BAD_ADDRESS;
        s->buffers[a].offset=(uint32_t)b;
        s->buffers[a].pitch=(uint32_t)g[5];
        s->buffers[a].width=(uint32_t)g[6];
        s->buffers[a].height=(uint32_t)g[7];
        return reply(c,0);
    case GCM_MODE: return a==1 || a==2?reply(c,0):PPU_UNSUPPORTED;
    case GCM_STATUS: return reply(c,s->flip_status);
    case GCM_RESET: s->flip_status=1; return reply(c,0);
    case H_CELLGCMSETFLIPSTATUS: s->flip_status=0; return reply(c,0);
    case GCM_WAIT: return reply(c,0); // flips happen in command order already
    case H_CELLGCMSETPREPAREFLIP:
        // Only queues the buffer. cellGcmSetFlipImmediate shows the entry whose number this returns.
        if (b>7 || !s->buffers[b].width || !gcm_append(c,(uint32_t)a,0x100,0)) return reply(c,GCM_FAILURE);
        s->prepared[s->prepared_next&7]=(uint8_t)b;
        return reply(c,s->prepared_next++&7);
    case GCM_FLIP: { // queue everything written so far, then the flip
        if (b>=8 || !s->buffers[b].width || !to_offset(s,get32(c,a+8),&v)) return PPU_UNSUPPORTED;
        if (a!=CONTEXT) { gcm_append(c,(uint32_t)a,0xfeac,(uint32_t)b); return reply(c,0); }
        if (s->engine) { // executed in FIFO order by the RSX thread
            // Two frames in flight at most. The caller repeats the call until there is room.
            if (s->engine->flips>=2) { c->pc-=4; s->yielded=1; if (engine_active(s)) kernel_sleep(s,20,0); return PPU_OK; }
            ++s->engine->flips;
            engine_queue(s->engine,v,(uint32_t)b);
            __atomic_thread_fence(__ATOMIC_RELEASE);
            ppu_write32(c,GCM_CONTROL,v);
            return reply(c,0);
        }
        ppu_write32(c,GCM_CONTROL,v);
        RsxStatus last;
        PpuStatus rc=rsx_advance(s,~0u,&last);
        if (rc) return rc;
        if (last==RSX_STARVED) return PPU_BAD_ADDRESS;
        if (s->rsx->reg[0x1808/4]) return PPU_UNSUPPORTED; // flip between BEGIN and END
        if (last==RSX_IDLE) { rc=flip(s,(unsigned)b); return rc?rc:reply(c,0); }
        gcm_append(c,CONTEXT,0xfeac,(uint32_t)b); // blocked on a semaphore
        if (to_offset(s,get32(c,CONTEXT+8),&v)) ppu_write32(c,GCM_CONTROL,v);
        return reply(c,0);
    }
    case GCM_CALLBACK: { // the command buffer is full: drain it and start over
        RsxStatus last;
        if (!to_offset(s,get32(c,a+8),&v)) return PPU_BAD_ADDRESS;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        if (!s->wrapping) { ppu_write32(c,GCM_CONTROL,v); s->wrapping=1; }
        if (s->engine) {
            if (!engine_idle(s->engine,v)) { c->pc=c->pc-4; s->yielded=1; return PPU_OK; }
            engine_hold(s);
            s->wrapping=0;
            uint32_t begin=get32(c,a);
            ppu_write32(c,a+8,begin);
            if (to_offset(s,begin,&v)) { x->get=v; ppu_write32(c,GCM_CONTROL,v); ppu_write32(c,GCM_CONTROL+4,v); }
            engine_release(s);
            return reply(c,0);
        }
        PpuStatus rc=rsx_advance(s,~0u,&last);
        if (rc) return rc;
        if (last!=RSX_IDLE) { c->pc=c->pc-4; s->yielded=1; s->rsx_blocked=0; return PPU_OK; } // wait for a semaphore
        s->wrapping=0;
        uint32_t begin=get32(c,a);
        ppu_write32(c,a+8,begin);
        if (to_offset(s,begin,&v)) { x->get=v; ppu_write32(c,GCM_CONTROL,v); ppu_write32(c,GCM_CONTROL+4,v); }
        return reply(c,0);
    }
    case H_CELLGCMGETCONTROLREGISTER: return reply(c,GCM_CONTROL);
    case H_CELLGCMGETLABELADDRESS: return reply(c,GCM_LABELS+16*((uint32_t)a&255));
    case H_CELLGCMGETREPORTDATAADDRESS: return reply(c,GCM_REPORTS+16*((uint32_t)a&2047));
    case H_CELLGCMGETREPORTDATAADDRESSLOCATION:
        if (b==0) return reply(c,GCM_REPORTS+16*((uint32_t)a&2047));
        return reply(c,rsx_io_address(x,0x0e000000+16*(uint32_t)a));
    case H_CELLGCMSETFLIPIMMEDIATE:
        if (a>7) return reply(c,GCM_FAILURE);
        a=s->prepared[a];
        if (!s->buffers[a].width) return PPU_UNSUPPORTED;
        if (s->engine) { __atomic_store_n(&s->engine->immediate,(uint32_t)a+1,__ATOMIC_RELEASE); return reply(c,0); }
        { PpuStatus rc=flip(s,(unsigned)a); return rc?rc:reply(c,0); }
    case H_CELLGCMGETDEFAULTCOMMANDWORDSIZE: return reply(c,s->cmd_size/4);
    case H_CELLGCMGETDEFAULTSEGMENTWORDSIZE: return reply(c,s->cmd_size/4); // one segment
    case H_CELLGCMGETREPORTDATALOCATION: case H_CELLGCMGETTIMESTAMPLOCATION: {
        uint64_t at=b?rsx_io_address(x,0x0e000000+16*(uint32_t)a):GCM_REPORTS+16*(uint64_t)(a&2047);
        if (!at || !pointer(c,at,16,16)) return PPU_BAD_ADDRESS;
        g[3]=id==H_CELLGCMGETREPORTDATALOCATION?get32(c,at+8):(uint64_t)get32(c,at)<<32|get32(c,at+4);
        return PPU_OK;
    }
    case H_CELLGCMGETNOTIFYDATAADDRESS: { uint32_t at=rsx_io_address(x,0x0f100000); g[3]=at?at+64*(uint32_t)a:0; return PPU_OK; }
    case H_CELLGCMSETUSERCOMMAND: return gcm_append(c,(uint32_t)a,0xeb00,(uint32_t)b)?PPU_OK:PPU_BAD_ADDRESS;
    case H_CELLGCMSETFLIPCOMMANDWITHWAITLABEL: // context, buffer, label, value
        if (b>7 || !gcm_append(c,(uint32_t)a,0x64,16*((uint32_t)g[5]&255)) || !gcm_append(c,(uint32_t)a,0x68,(uint32_t)g[6]) || !gcm_append(c,(uint32_t)a,0xfeac,(uint32_t)b)) return PPU_BAD_ADDRESS;
        return PPU_OK;
    case H_CELLGCMGETREPORT: return reply(c,get32(c,GCM_REPORTS+16*(uint64_t)(b&2047)+8));
    case H_CELLGCMGETTIMESTAMP: {
        uint64_t at=GCM_REPORTS+16*(uint64_t)(a&2047);
        g[3]=(uint64_t)get32(c,at)<<32|get32(c,at+4); return PPU_OK;
    }
    case H_CELLGCMSETFLIPHANDLER: s->flip_handler=(uint32_t)a; return reply(c,0);
    case H_CELLGCMSETVBLANKHANDLER: s->vblank_handler=(uint32_t)a; return reply(c,0);
    case H_CELLGCMSETUSERHANDLER: s->user_handler=(uint32_t)a; return reply(c,0);
    case H_CELLGCMSETGRAPHICSHANDLER: s->graphics_handler=(uint32_t)a; return reply(c,0);
    case H_CELLGCMGETVBLANKCOUNT: g[3]=s->vblanks; return PPU_OK;
    case H_CELLGCMGETLASTFLIPTIME: g[3]=s->last_flip; return PPU_OK;
    case H_CELLGCMSETVBLANKFREQUENCY: return reply(c,a==1 || a==2?0:GCM_INVALID_VALUE);
    case H_CELLGCMMAPMAINMEMORY: {
        uint32_t size=(uint32_t)b; unsigned at=0,run=0;
        if ((a|b)&0xfffff || !size) return reply(c,GCM_ALIGNMENT);
        if (!pointer(c,g[5],4,4)) return PPU_BAD_ADDRESS;
        for (;at<0x100 && run<size>>20;at++) run=x->io[at]?0:run+1;
        if (run<size>>20) return reply(c,0x80210001u);
        at-=run;
        if (!io_map(c,s,(uint32_t)a,at<<20,size)) return reply(c,GCM_FAILURE);
        ppu_write32(c,g[5],at<<20);
        return reply(c,0);
    }
    case H_CELLGCMMAPEAIOADDRESS: case H_CELLGCMMAPEAIOADDRESSWITHFLAGS: return reply(c,io_map(c,s,(uint32_t)a,(uint32_t)b,(uint32_t)g[5])?0:GCM_FAILURE);
    case H_CELLGCMUNMAPIOADDRESS: case H_CELLGCMUNMAPEAIOADDRESS: { // releases the block that starts here
        uint32_t offset=(uint32_t)a;
        if (id==H_CELLGCMUNMAPEAIOADDRESS && !to_offset(s,(uint32_t)a,&offset)) return reply(c,GCM_FAILURE);
        unsigned page=offset>>20;
        if (page>=RSX_IO_PAGES || !x->io[page]) return reply(c,GCM_FAILURE);
        for (unsigned ea=x->io[page];page<RSX_IO_PAGES && x->io[page]==ea;page++,ea++) io_unmap(c,s,page);
        return reply(c,0);
    }
    case H_CELLGCMGETOFFSETTABLE:
        if (!pointer(c,a,8,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,a,GCM_IO_TABLE); ppu_write32(c,a+4,GCM_EA_TABLE);
        return reply(c,0);
    case H_CELLGCMSETDEFAULTCOMMANDBUFFER:
        ppu_write32(c,s->gcm_pointer,CONTEXT); // the title goes back to the context of the library, which kept its place
        return PPU_OK;
    case H_CELLGCMSETUPCONTEXTDATA:
        if (!pointer(c,a,16,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,a,(uint32_t)b); ppu_write32(c,a+4,(uint32_t)(b+g[5]-4)); ppu_write32(c,a+8,(uint32_t)b); ppu_write32(c,a+12,(uint32_t)g[6]);
        return reply(c,0);
    // Tiling and depth culling only change how the GPU lays out memory. This RSX keeps linear storage.
    case H_CELLGCMSETTILE: case H_CELLGCMSETTILEINFO: case H_CELLGCMBINDTILE: case H_CELLGCMUNBINDTILE: case H_CELLGCMSETZCULL: case H_CELLGCMBINDZCULL: case H_CELLGCMUNBINDZCULL:
    case H_CELLGCMSETINVALIDATETILE:
        return reply(c,0);
    default: return PPU_UNSUPPORTED;
    }
}
