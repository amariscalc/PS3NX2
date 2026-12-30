// SPDX-License-Identifier: GPL-2.0-only
// cellFs calls beyond the plain LV2 ones: transfers at an offset and asynchronous transfers. The completion functions
// of the title run one after another on a guest thread of their own. Layouts follow RPCS3's cellFs.h.
enum { AIO_JOBS=32, AIO_THREAD=0x1fffe00 };
static void aio_events(Session *s) {
    if (!s->aio.count) return;
    for (unsigned k=1;k<THREADS;k++) if (s->threads[k].id==AIO_THREAD && s->threads[k].state!=UNUSED) return;
    AioJob *j=s->aio.job+s->aio.head;
    Ppu *c=&s->threads[0].cpu;
    GuestThread *t;
    uint32_t tls=new_tls(s);
    if (create_thread(c,s,j->opd,tls?tls+0x7030:0,j->control,0,1000,0x4000,0,&t)) { if (tls) heap_free(s,tls); return; } // again after the next slice
    uint64_t done;
    uint32_t rc=vfs_at(c,&s->fs,j->fd,j->offset,j->buffer,j->size,j->write,&done);
    --s->report->workers;
    t->id=AIO_THREAD; t->tls=tls; t->state=READY;
    t->cpu.gpr[4]=(uint64_t)(int64_t)(int32_t)(rc==1?0x8001000du:rc); t->cpu.gpr[5]=j->id; t->cpu.gpr[6]=done;
    s->aio.head=(s->aio.head+1)%AIO_JOBS; --s->aio.count;
}
static PpuStatus files_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,done;
    unsigned id=(unsigned)g[11];
    switch (id) {
    case H_CELLFSREADWITHOFFSET: case H_CELLFSWRITEWITHOFFSET: { // file, offset, buffer, size, transferred
        if (g[7] && !pointer(c,g[7],8,8)) return PPU_BAD_ADDRESS;
        uint32_t rc=id==H_CELLFSWRITEWITHOFFSET && !g[5]?0x8001000du:vfs_at(c,&s->fs,(uint32_t)g[3],g[4],(uint32_t)g[5],g[6],id==H_CELLFSWRITEWITHOFFSET,&done);
        if (rc==1) return PPU_BAD_ADDRESS;
        if (id==H_CELLFSWRITEWITHOFFSET && !g[5]) done=0;
        if (g[7]) put64(c,(uint32_t)g[7],done);
        return reply(c,rc);
    }
    case H_CELLFSAIOINIT: ++s->aio.users; return reply(c,0);
    case H_CELLFSAIOFINISH: if (s->aio.users) --s->aio.users; return reply(c,0); // what was accepted still completes
    case H_CELLFSAIOREAD: case H_CELLFSAIOWRITE: { // control block, where the number goes, completion function
        if (!s->aio.users) return reply(c,0x8001002fu);
        if (!pointer(c,g[3],40,8) || !pointer(c,g[4],4,4) || !pointer(c,g[5],8,4)) return PPU_BAD_ADDRESS;
        if (s->aio.count==AIO_JOBS) return reply(c,0x80010001u);
        uint32_t a=(uint32_t)g[3];
        AioJob *j=s->aio.job+(s->aio.head+s->aio.count++)%AIO_JOBS;
        *j=(AioJob){.control=a,.opd=(uint32_t)g[5],.id=++s->aio.serial,.fd=get32(c,a),.offset=(uint64_t)get32(c,a+8)<<32|get32(c,a+12),.buffer=get32(c,a+16),
            .size=(uint64_t)get32(c,a+24)<<32|get32(c,a+28),.write=id==H_CELLFSAIOWRITE};
        ppu_write32(c,g[4],j->id);
        return reply(c,0);
    }
    }
    return vfs_space(c,&s->fs,id==H_CELLFSGETBLOCKSIZE);
}
