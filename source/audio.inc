// SPDX-License-Identifier: MIT
// cellAudio. Eight ports with ring buffers in guest memory are mixed every 256
// frames at 48 kHz of guest time. cellAudioAddData submits its block directly.
#define AUDIO_ERROR 0x80310700u
#define AUDIO_BASE 0x60000000u
enum { AUDIO_PORTS=8, AUDIO_PORT_BYTES=0x40000, AUDIO_INDEX=AUDIO_PORTS*AUDIO_PORT_BYTES };
static uint64_t audio_time(uint64_t block) { return block*16000/3; } // 256 frames are 5333.3 microseconds
static float audio_sample(const uint8_t *p) {
    uint32_t v=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    float f; memcpy(&f,&v,4);
    return isfinite(f)?f:0;
}
// Downmix weights of one frame: front, center, LFE, rear and side channels.
static void audio_mix(double out[512],const uint8_t *in,unsigned channels,double gain) {
    static const double weight[]={0.70710678,0.5,0.70710678,0.70710678};
    for (unsigned i=0;i<256;i++,in+=4*channels) for (unsigned k=0;k<2;k++) {
        double v=audio_sample(in+4*k);
        if (channels>2) {
            v+=audio_sample(in+8)*weight[0]+audio_sample(in+12)*weight[1]+audio_sample(in+16+4*k)*weight[2];
            if (channels==8) v+=audio_sample(in+24+4*k)*weight[3];
        }
        out[2*i+k]+=v*gain;
    }
}
// With a clock that runs by itself the blocks are mixed on their own thread, so heavy
// PPU, SPU or RSX work cannot delay them. The lock covers the port table.
static _Thread_local int on_mixer;
typedef struct Mixer { Session *session; PlatformThread *thread; HostLock lock,out; uint32_t quit,notes; Ppu cpu; } Mixer;
static void mixer_lock(const Session *s) { if (s->mixer) host_lock(&s->mixer->lock,1); }
static void mixer_unlock(const Session *s) { if (s->mixer) host_unlock(&s->mixer->lock); }
static int audio_submit(Session *s,const double mix[512]) {
    int16_t pcm[512];
    unsigned clipped=0;
    double volume=s->io && s->io->volume?s->io->volume/100.:1;
    for (unsigned i=0;i<512;i++) { double v=mix[i]*volume; clipped+=v>1 || v<-1; pcm[i]=v>=1?32767:v<=-1?-32768:(int16_t)(v*32767); }
    __atomic_add_fetch(&s->report->audio_clipped,clipped,__ATOMIC_RELAXED);
    if (s->io && s->io->audio) {
        uint32_t tag=on_mixer?2:1;
        if (s->mixer) host_lock(&s->mixer->out,tag);
        int ok=s->io->audio(s->io->user,pcm);
        if (s->mixer) host_unlock(&s->mixer->out);
        if (!ok) return 0;
    }
    __atomic_add_fetch(&s->report->audio_blocks,1,__ATOMIC_RELAXED);
    return 1;
}
static int audio_live(const Session *s) {
    if (!s->audio.ready) return 0;
    if (s->audio.queues) return 1; // events keep their rhythm without a running port
    for (unsigned i=0;i<AUDIO_PORTS;i++) if (s->audio.port[i].state==2 && s->audio.port[i].ring) return 1;
    return 0;
}
static uint64_t audio_next(const Session *s) { return s->audio.start+audio_time(s->audio.blocks+1); }
static int audio_running(const Session *s) { mixer_lock(s); int v=audio_live(s); mixer_unlock(s); return v; }
static uint64_t audio_due(const Session *s) { mixer_lock(s); uint64_t v=audio_next(s); mixer_unlock(s); return v; }
// Mixes the block that is due into mix. Returns whether a port contributed.
static int audio_block(Session *s,Ppu *c,uint64_t now,double mix[512]) {
    int any=0;
    memset(mix,0,512*sizeof *mix);
    for (unsigned i=0;i<AUDIO_PORTS;i++) {
        AudioPort *p=s->audio.port+i;
        if (p->state!=2 || !p->ring) continue; // nobody asked for the ring buffer
        uint32_t bytes=256*4*p->channels,at=AUDIO_BASE+i*AUDIO_PORT_BYTES+p->position*bytes;
        uint8_t *data=ppu_at(c,at,bytes);
        if (data) { audio_mix(mix,data,p->channels,p->level); memset(data,0,bytes); ppu_dirty(c,at,bytes); }
        p->position=(p->position+1)%p->blocks;
        p->stamp=now; ++p->tag;
        put64(c,AUDIO_BASE+AUDIO_INDEX+8*i,p->position);
        any=1;
    }
    ++s->audio.blocks;
    return any;
}
static void audio_catch_up(Session *s,uint64_t now) { // the emulation fell behind: drop time instead of bursting
    if (now<audio_next(s)+audio_time(16)) return;
    uint64_t skip=(now-audio_next(s))*3/16000;
    __atomic_add_fetch(&s->report->audio_underruns,(unsigned)skip,__ATOMIC_RELAXED);
    s->audio.blocks+=skip;
}
static void audio_notify(Session *s) { for (unsigned i=0;i<QUEUES;i++) if (s->queues[i].id && s->queues[i].audio) { QueueEvent e={{s->queues[i].key,0,0,0}}; queue_send(s,s->queues[i].id,&e); } }
static void mixer_work(void *user) {
    Mixer *m=user;
    Session *s=m->session;
    on_mixer=1;
    while (!__atomic_load_n(&m->quit,__ATOMIC_ACQUIRE)) {
        double mix[512];
        int any=0; uint64_t wait=1000;
        host_lock(&m->lock,2);
        uint64_t now=s->clock(s->io->user);
        if (!audio_live(s)) { if (s->audio.ready) { s->audio.start=now; s->audio.blocks=0; } }
        else {
            audio_catch_up(s,now);
            if (now>=audio_next(s)) { any=audio_block(s,&m->cpu,now,mix); wait=0; __atomic_add_fetch(&m->notes,1,__ATOMIC_RELEASE); }
            else if (audio_next(s)-now<wait) wait=audio_next(s)-now;
        }
        host_unlock(&m->lock);
        if (any) audio_submit(s,mix);
        if (wait) platform_sleep((uint32_t)wait);
    }
}
static void mixer_start(Session *s) {
    if (s->mixer || !s->clock || !s->io->audio_thread || !(s->mixer=calloc(1,sizeof *s->mixer))) return;
    Mixer *m=s->mixer;
    m->session=s;
    ppu_init(&m->cpu,NULL,0,0);
    m->cpu.map=s->map; m->cpu.user=s;
    if (!(m->thread=platform_thread(mixer_work,m,1,PLATFORM_AUDIO))) { free(m); s->mixer=NULL; }
    else s->report->audio_thread=1;
}
static void mixer_stop(Session *s) {
    if (!s->mixer) return;
    __atomic_store_n(&s->mixer->quit,1,__ATOMIC_RELEASE);
    platform_join(s->mixer->thread);
    free(s->mixer);
    s->mixer=NULL;
}
static void audio_events(Session *s) {
    if (s->mixer) { for (uint32_t n=__atomic_exchange_n(&s->mixer->notes,0,__ATOMIC_ACQUIRE);n;n--) audio_notify(s); return; }
    if (!audio_live(s)) { if (s->audio.ready) { s->audio.start=guest_now(s); s->audio.blocks=0; } return; }
    uint64_t now=guest_now(s);
    audio_catch_up(s,now);
    while (now>=audio_next(s)) {
        double mix[512];
        if (audio_block(s,&s->threads[0].cpu,now,mix)) audio_submit(s,mix);
        audio_notify(s);
    }
}
static PpuStatus audio_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11];
    if (id==AUDIO_INIT) {
        if (s->audio.ready) return reply(c,AUDIO_ERROR+1);
        if (!guest_map_add(s->map,AUDIO_BASE,AUDIO_INDEX+65536)) return reply(c,AUDIO_ERROR+0xb);
        s->audio.ready=1; s->audio.start=guest_now(s); s->audio.blocks=0;
        mixer_start(s);
        return reply(c,0);
    }
    if (!s->audio.ready) return reply(c,AUDIO_ERROR+3);
    if (id==AUDIO_QUIT) {
        crew_hold(s); guest_map_remove(s->map,AUDIO_BASE); crew_release(s);
        for (unsigned i=0;i<QUEUES;i++) s->queues[i].audio=0;
        memset(&s->audio,0,sizeof s->audio);
        return reply(c,0);
    }
    switch (id) {
    case AUDIO_OPEN: {
        if (!pointer(c,g[3],28,8) || !pointer(c,g[4],4,4)) return PPU_BAD_ADDRESS;
        uint32_t channels=get32(c,g[3]+4),blocks=get32(c,g[3]+12),attribute=get32(c,g[3]+20),level=get32(c,g[3]+24);
        if (get32(c,g[3]) || (channels!=2 && channels!=8) || get32(c,g[3]+8) || (blocks!=2 && blocks!=4 && blocks!=8 && blocks!=16 && blocks!=32)) return reply(c,AUDIO_ERROR+4);
        if (blocks<8) return reply(c,AUDIO_ERROR+4);
        unsigned i=0;
        while (i<AUDIO_PORTS && s->audio.port[i].state) ++i;
        if (i==AUDIO_PORTS) return reply(c,AUDIO_ERROR+5);
        float f; memcpy(&f,&level,4);
        s->audio.port[i]=(AudioPort){.state=1,.channels=channels,.blocks=blocks,.level=attribute&0x1000 && isfinite(f)?f:1};
        memset(ppu_at(c,AUDIO_BASE+i*AUDIO_PORT_BYTES,AUDIO_PORT_BYTES),0,AUDIO_PORT_BYTES);
        put64(c,AUDIO_BASE+AUDIO_INDEX+8*i,0);
        ppu_write32(c,g[4],i);
        return reply(c,0);
    }
    case H_CELLAUDIOCREATENOTIFYEVENTQUEUE: case H_CELLAUDIOCREATENOTIFYEVENTQUEUEEX: {
        if (!pointer(c,g[3],4,4) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        EventQueue *q=new_queue(s,1,32,UINT64_C(0x80004d494f323221)+s->audio.keys++);
        if (!q) return reply(c,AUDIO_ERROR+0xb);
        ppu_write32(c,g[3],q->id); put64(c,(uint32_t)g[4],q->key);
        return reply(c,0);
    }
    case H_CELLAUDIOSETNOTIFYEVENTQUEUE: case H_CELLAUDIOSETNOTIFYEVENTQUEUEEX: case H_CELLAUDIOREMOVENOTIFYEVENTQUEUE: {
        int on=id!=H_CELLAUDIOREMOVENOTIFYEVENTQUEUE;
        for (unsigned i=0;i<QUEUES;i++) if (s->queues[i].id && s->queues[i].key==g[3]) {
            if (s->queues[i].audio==on) return reply(c,AUDIO_ERROR+0xd-(on?0:0));
            s->queues[i].audio=on;
            s->audio.queues+=on?1:-1;
            return reply(c,0);
        }
        return reply(c,AUDIO_ERROR+0xe);
    }
    }
    if (g[3]>=AUDIO_PORTS || !s->audio.port[g[3]].state) return reply(c,AUDIO_ERROR+7);
    AudioPort *p=s->audio.port+g[3];
    uint32_t index=(uint32_t)g[3];
    switch (id) {
    case AUDIO_CLOSE: p->state=0; return reply(c,0);
    case AUDIO_START: if (p->state==2) return reply(c,AUDIO_ERROR+6); p->state=2; if (!s->audio.blocks) s->audio.start=guest_now(s); return reply(c,0);
    case AUDIO_STOP: if (p->state!=2) return reply(c,AUDIO_ERROR+8); p->state=1; return reply(c,0);
    case H_CELLAUDIOSETPORTLEVEL: p->level=isfinite(c->fpr[1])?(float)c->fpr[1]:0; return reply(c,0);
    case H_CELLAUDIOGETPORTCONFIG: {
        uint64_t o=g[4];
        if (!pointer(c,o,32,8)) return PPU_BAD_ADDRESS;
        p->ring=1;
        ppu_write32(c,o,AUDIO_BASE+AUDIO_INDEX+8*index); ppu_write32(c,o+4,(uint32_t)p->state);
        put64(c,(uint32_t)o+8,p->channels); put64(c,(uint32_t)o+16,p->blocks);
        ppu_write32(c,o+24,1024*p->channels*p->blocks); ppu_write32(c,o+28,AUDIO_BASE+index*AUDIO_PORT_BYTES);
        return reply(c,0);
    }
    case H_CELLAUDIOGETPORTTIMESTAMP:
        if (!pointer(c,g[5],8,8)) return PPU_BAD_ADDRESS;
        if (p->state!=2) return reply(c,AUDIO_ERROR+8);
        if (g[4]>p->tag) return reply(c,AUDIO_ERROR+9);
        put64(c,(uint32_t)g[5],p->stamp-audio_time(p->tag-g[4]));
        return reply(c,0);
    case H_CELLAUDIOGETPORTBLOCKTAG:
        if (!pointer(c,g[5],8,8)) return PPU_BAD_ADDRESS;
        if (p->state!=2) return reply(c,AUDIO_ERROR+8);
        if (g[4]>=p->blocks) return reply(c,AUDIO_ERROR+4);
        // The tag of the last pass over that block.
        put64(c,(uint32_t)g[5],p->tag+(g[4]>=p->position?g[4]-p->position:g[4]+p->blocks-p->position));
        return reply(c,0);
    }
    if (p->state!=2) return reply(c,AUDIO_ERROR+8);
    if (g[5]!=256) return reply(c,AUDIO_ERROR+4);
    unsigned channels=id==AUDIO_ADD2?2:id==AUDIO_ADD6?6:p->channels;
    if (channels>p->channels) return reply(c,AUDIO_ERROR+4);
    if (!pointer(c,g[4],256*channels*4,4)) return PPU_BAD_ADDRESS;
    if (!s->unbounded && s->report->audio_blocks>=1875) return PPU_BUDGET;
    double gain=c->fpr[1],mix[512]={0};
    if (!isfinite(gain)) gain=0;
    gain=gain>16?16:gain< -16?-16:gain;
    audio_mix(mix,ppu_at(c,g[4],256*channels*4),channels,gain);
    mixer_unlock(s); // the device may make this wait
    int sent=audio_submit(s,mix);
    mixer_lock(s);
    return reply(c,sent?0:AUDIO_ERROR+2);
}
