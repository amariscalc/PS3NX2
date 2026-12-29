// SPDX-License-Identifier: MIT
// One synchronous stereo port. Input is a 256-frame block of BE floats.
static PpuStatus audio_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    const uint32_t err=0x80310700u;
    if (g[11]==AUDIO_INIT) {
        if (s->audio_state) return reply(c,err+1);
        s->audio_state=1;
        return reply(c,0);
    }
    if (!s->audio_state) return reply(c,err+3);
    if (g[11]==AUDIO_QUIT) {
        s->audio_state=0;
        return reply(c,0);
    }
    if (g[11]==AUDIO_OPEN) {
        if (s->audio_state!=1) return reply(c,err+5);
        if (!pointer(c,g[3],28,8) || !pointer(c,g[4],4,4)) return PPU_BAD_ADDRESS;
        uint32_t p[6];
        for (unsigned i=0;i<6;i++) ppu_read32(c,g[3]+4*i,&p[i]);
        if (p[0] || p[1]!=2 || p[2] || (p[3]!=8 && p[3]!=16 && p[3]!=32) ||
            p[4] || p[5]) return reply(c,err+4);
        ppu_write32(c,g[4],0);
        s->audio_state=2;
        return reply(c,0);
    }
    if (g[3] || s->audio_state<2) return reply(c,err+7);
    if (g[11]==AUDIO_CLOSE) s->audio_state=1;
    else if (g[11]==AUDIO_START) {
        if (s->audio_state==3) return reply(c,err+6);
        s->audio_state=3;
    } else {
        if (s->audio_state!=3) return reply(c,err+8);
        if (g[11]==AUDIO_STOP) s->audio_state=2;
        else {
            if (g[5]!=256) return reply(c,err+4);
            if (!pointer(c,g[4],2048,4)) return PPU_BAD_ADDRESS;
            if (s->report->audio_blocks>=1875) return PPU_BUDGET;
            double gain=c->fpr[1];
            if (!isfinite(gain)) gain=0;
            gain=gain>16?16:gain< -16?-16:gain;
            int16_t pcm[512];
            for (unsigned i=0;i<512;i++) {
                uint32_t bits;
                float sample;
                ppu_read32(c,g[4]+4*i,&bits);
                memcpy(&sample,&bits,4);
                double v=isfinite(sample)?sample*gain:0;
                pcm[i]=v>=1?32767:v<=-1?-32768:(int16_t)(v*32767);
            }
            if (s->io && s->io->audio && !s->io->audio(s->io->user,pcm))
                return reply(c,err+2);
            ++s->report->audio_blocks;
        }
    }
    return reply(c,0);
}
