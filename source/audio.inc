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
static int audio_submit(Session *s,const double mix[512]) {
    int16_t pcm[512];
    unsigned clipped=0;
    double volume=s->io && s->io->volume?s->io->volume/100.:1;
    for (unsigned i=0;i<512;i++) { double v=mix[i]*volume; clipped+=v>1 || v<-1; pcm[i]=v>=1?32767:v<=-1?-32768:(int16_t)(v*32767); }
    s->report->audio_clipped+=clipped;
    if (s->io && s->io->audio && !s->io->audio(s->io->user,pcm)) return 0;
    ++s->report->audio_blocks;
    return 1;
}
static int audio_running(const Session *s) {
    if (!s->audio.ready) return 0;
    if (s->audio.queues) return 1; // events keep their rhythm without a running port
    for (unsigned i=0;i<AUDIO_PORTS;i++) if (s->audio.port[i].state==2 && s->audio.port[i].ring) return 1;
    return 0;
}
static uint64_t audio_due(const Session *s) { return s->audio.start+audio_time(s->audio.blocks+1); }
static void audio_events(Session *s) {
    if (!audio_running(s)) { if (s->audio.ready) { s->audio.start=guest_now(s); s->audio.blocks=0; } return; }
    Ppu *c=&s->threads[0].cpu;
    uint64_t now=guest_now(s);
    if (now>=audio_due(s)+audio_time(16)) { // the emulation fell behind: drop time instead of bursting
        uint64_t skip=(now-audio_due(s))*3/16000;
        s->report->audio_underruns+=(unsigned)skip;
        s->audio.blocks+=skip;
    }
    while (now>=audio_due(s)) {
        double mix[512]={0};
        int any=0;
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
        if (any) audio_submit(s,mix);
        for (unsigned i=0;i<QUEUES;i++) if (s->queues[i].id && s->queues[i].audio) { QueueEvent e={{s->queues[i].key,0,0,0}}; queue_send(s,s->queues[i].id,&e); }
    }
}
static PpuStatus audio_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11];
    if (id==AUDIO_INIT) {
        if (s->audio.ready) return reply(c,AUDIO_ERROR+1);
        if (!guest_map_add(s->map,AUDIO_BASE,AUDIO_INDEX+65536)) return reply(c,AUDIO_ERROR+0xb);
        s->audio.ready=1; s->audio.start=guest_now(s); s->audio.blocks=0;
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
    return reply(c,audio_submit(s,mix)?0:AUDIO_ERROR+2);
}
