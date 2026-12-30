// SPDX-License-Identifier: GPL-2.0-only
// cellSync: mutexes, barriers, reader-writer buffers and queues in shared memory.
// Layouts and transitions follow RPCS3's cellSync.h. SPU code changes the same
// words with atomic line commands, so every transition holds the line lock.
enum { SYNC_AGAIN=0x80410101u, SYNC_INVAL, SYNC_BUSY=0x8041010au, SYNC_ABORT=0x8041010cu, SYNC_ALIGN=0x80410110u, SYNC_NULL };
static PpuStatus again(Ppu *,Session *);
static int guest_move(Ppu *c,uint32_t to,uint32_t from,uint32_t n) {
    uint8_t *d=ppu_at(c,to,n); const uint8_t *p=ppu_at(c,from,n);
    if (!d || !p) return 0;
    memmove(d,p,n); ppu_dirty(c,to,n);
    return 1;
}
static PpuStatus sync_library(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4],id=(uint32_t)g[11],word,align=id<=H_CELLSYNCBARRIERTRYWAIT?4:id<=H_CELLSYNCRWMTRYWRITE?16:32;
    if (!a) return reply(c,SYNC_NULL);
    if (a&(align-1) || !ppu_at(c,a,align)) return reply(c,SYNC_ALIGN);
    uint32_t *lock=NULL;
    PpuStatus rc=PPU_OK;
    #define DONE(v) do { line_updated(lock); line_unlock(lock); return reply(c,(v)); } while (0)
    #define RETRY() do { line_updated(lock); line_unlock(lock); return again(c,s); } while (0)
    lock=line_lock(a);
    word=get32(c,a);
    switch (id) {
    case H_CELLSYNCMUTEXINITIALIZE: ppu_write32(c,a,0); DONE(0);
    case H_CELLSYNCMUTEXLOCK: { // a ticket: release count above, acquire count below
        GuestThread *t=s->threads+s->current;
        if (t->sync_at!=a) { t->sync_at=a; t->turn=word&0xffff; word=(word&0xffff0000u)|((word+1)&0xffff); ppu_write32(c,a,word); }
        if (word>>16!=t->turn) RETRY();
        t->sync_at=0; DONE(0);
    }
    case H_CELLSYNCMUTEXTRYLOCK: if (word>>16!=(word&0xffff)) DONE(SYNC_BUSY); ppu_write32(c,a,(word&0xffff0000u)|((word+1)&0xffff)); DONE(0);
    case H_CELLSYNCMUTEXUNLOCK: ppu_write32(c,a,word+0x10000); DONE(0);
    case H_CELLSYNCBARRIERINITIALIZE: if (!(b&0xffff) || (b&0xffff)>32767) DONE(SYNC_INVAL); ppu_write32(c,a,b&0xffff); DONE(0);
    case H_CELLSYNCBARRIERNOTIFY: case H_CELLSYNCBARRIERTRYNOTIFY: {
        if (word>>31) { if (id==H_CELLSYNCBARRIERNOTIFY) RETRY(); DONE(SYNC_BUSY); }
        uint32_t v=(word>>16)+1;
        if (v==(word&0xffff)) v|=0x8000;
        ppu_write32(c,a,v<<16|(word&0xffff)); DONE(0);
    }
    case H_CELLSYNCBARRIERWAIT: case H_CELLSYNCBARRIERTRYWAIT: {
        if (!(word>>31)) { if (id==H_CELLSYNCBARRIERWAIT) RETRY(); DONE(SYNC_BUSY); }
        uint32_t v=((word>>16)-1)&0xffff;
        if (v==0x8000) v=0;
        ppu_write32(c,a,v<<16|(word&0xffff)); DONE(0);
    }
    case H_CELLSYNCRWMINITIALIZE: {
        uint32_t n=(uint32_t)g[5];
        if (!b) DONE(SYNC_NULL);
        if (b&127) DONE(SYNC_ALIGN);
        if (n%128 || n>0x4000) DONE(SYNC_INVAL);
        ppu_write32(c,a,0); ppu_write32(c,a+4,n); put64(c,a+8,b); DONE(0);
    }
    case H_CELLSYNCRWMREAD: case H_CELLSYNCRWMTRYREAD: // copies are atomic here: one emulation thread, and SPUs respect the counters
        if (!b) DONE(SYNC_NULL);
        if (word&0xffff) { if (id==H_CELLSYNCRWMREAD) RETRY(); DONE(SYNC_BUSY); }
        ppu_write32(c,a,word+0x10000); line_updated(lock); line_unlock(lock);
        if (!guest_move(c,b,get32(c,a+12),get32(c,a+4))) rc=PPU_BAD_ADDRESS;
        lock=line_lock(a); ppu_write32(c,a,get32(c,a)-0x10000); line_updated(lock); line_unlock(lock);
        return rc?rc:reply(c,0);
    case H_CELLSYNCRWMWRITE: case H_CELLSYNCRWMTRYWRITE:
        if (!b) DONE(SYNC_NULL);
        if (word) { if (id==H_CELLSYNCRWMWRITE) RETRY(); DONE(SYNC_BUSY); }
        ppu_write32(c,a,1); line_updated(lock); line_unlock(lock);
        if (!guest_move(c,get32(c,a+12),b,get32(c,a+4))) rc=PPU_BAD_ADDRESS;
        lock=line_lock(a); ppu_write32(c,a,0); line_updated(lock); line_unlock(lock);
        return rc?rc:reply(c,0);
    case H_CELLSYNCQUEUEINITIALIZE: {
        uint32_t n=(uint32_t)g[5],depth=(uint32_t)g[6];
        if (n && !b) DONE(SYNC_NULL);
        if (b&15) DONE(SYNC_ALIGN);
        if (!depth || n%16) DONE(SYNC_INVAL);
        put64(c,a,0); ppu_write32(c,a+8,n); ppu_write32(c,a+12,depth); put64(c,a+16,b); put64(c,a+24,0); DONE(0);
    }
    }
    // Queues: next in the low 24 bits of the first word under the pop flag, count in the second under the push flag
    uint32_t w2=get32(c,a+4),next=word&0xffffff,count=w2&0xffffff,pop=word>>24,push=w2>>24,size=get32(c,a+8),depth=get32(c,a+12),data=get32(c,a+20);
    if (next>depth || count>depth || !depth) { line_updated(lock); line_unlock(lock); return PPU_BAD_ADDRESS; }
    switch (id) {
    case H_CELLSYNCQUEUEPUSH: case H_CELLSYNCQUEUETRYPUSH:
        if (!b) DONE(SYNC_NULL);
        if (push || count+pop>=depth) { if (id==H_CELLSYNCQUEUEPUSH) RETRY(); DONE(SYNC_BUSY); }
        ppu_write32(c,a,pop<<24|(next+1==depth?0:next+1)); ppu_write32(c,a+4,1u<<24|(count+1)); line_updated(lock); line_unlock(lock);
        if (size && !guest_move(c,data+next*size,b,size)) rc=PPU_BAD_ADDRESS;
        lock=line_lock(a); ppu_write32(c,a+4,get32(c,a+4)&0xffffff); line_updated(lock); line_unlock(lock);
        return rc?rc:reply(c,0);
    case H_CELLSYNCQUEUEPOP: case H_CELLSYNCQUEUETRYPOP: case H_CELLSYNCQUEUEPEEK: case H_CELLSYNCQUEUETRYPEEK: {
        if (!b) DONE(SYNC_NULL);
        if (pop || count<=push) { if (id==H_CELLSYNCQUEUEPOP || id==H_CELLSYNCQUEUEPEEK) RETRY(); DONE(SYNC_BUSY); }
        uint32_t at=(next+depth-count)%depth;
        ppu_write32(c,a,1u<<24|next);
        if (id==H_CELLSYNCQUEUEPOP || id==H_CELLSYNCQUEUETRYPOP) ppu_write32(c,a+4,push<<24|(count-1));
        line_updated(lock); line_unlock(lock);
        if (size && !guest_move(c,b,data+at*size,size)) rc=PPU_BAD_ADDRESS;
        lock=line_lock(a); ppu_write32(c,a,get32(c,a)&0xffffff); line_updated(lock); line_unlock(lock);
        return rc?rc:reply(c,0);
    }
    case H_CELLSYNCQUEUESIZE: DONE(count);
    case H_CELLSYNCQUEUECLEAR: if (pop || push) RETRY(); put64(c,a,0); DONE(0);
    }
    line_updated(lock); line_unlock(lock);
    return PPU_UNSUPPORTED;
    #undef DONE
    #undef RETRY
}
