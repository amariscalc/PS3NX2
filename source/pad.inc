// SPDX-License-Identifier: MIT
// cellPad for up to seven controllers, and empty keyboard and mouse ports.
#define PAD_ERROR 0x80121100u
enum { PAD_PORTS=7 };
static int pad_state(Session *s,unsigned port,GuestPad *p) {
    *p=(GuestPad){.sticks=0x80808080u};
    if (s->io && s->io->pad) return s->io->pad(s->io->user,port,p) && p->connected;
    if (port) return 0;
    p->connected=1;
    p->buttons=s->io && s->io->buttons?s->io->buttons(s->io->user):0;
    if (s->io && s->io->sticks) p->sticks=s->io->sticks(s->io->user);
    return 1;
}
static void put_half(uint8_t *p,unsigned index,unsigned v) { p[4+2*index]=(uint8_t)(v>>8); p[5+2*index]=(uint8_t)v; }
static PpuStatus pad_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4];
    unsigned id=(unsigned)g[11];
    GuestPad p;
    if (id==PAD_INIT) {
        if (s->pad_ready) return reply(c,PAD_ERROR+3);
        if (!a || a>127) return reply(c,PAD_ERROR+2);
        s->pad_ready=(unsigned)a;
        memset(s->pad_setting,0,sizeof s->pad_setting);
        return reply(c,0);
    }
    if (!s->pad_ready) return reply(c,PAD_ERROR+4);
    unsigned most=s->pad_ready<PAD_PORTS?s->pad_ready:PAD_PORTS;
    if (id==PAD_END) { s->pad_ready=0; return reply(c,0); }
    if (id==PAD_INFO2 || id==H_CELLPADGETINFO) {
        unsigned size=id==PAD_INFO2?124:648,now=0;
        if (!pointer(c,a,size,4)) return PPU_BAD_ADDRESS;
        uint8_t *q=ppu_at(c,a,size);
        memset(q,0,size); ppu_dirty(c,a,size);
        ppu_write32(c,a,s->pad_ready);
        for (unsigned i=0;i<most;i++) {
            int on=pad_state(s,i,&p);
            // Status bit 1 reports a connection change since the last query.
            unsigned status=(unsigned)on|(on!=(int)(s->pad_seen>>i&1)?2u:0);
            now+=(unsigned)on;
            if (id==PAD_INFO2) {
                ppu_write32(c,a+12+4*i,status);
                ppu_write32(c,a+40+4*i,s->pad_setting[i]);
                ppu_write32(c,a+68+4*i,on?0x1f:0); // PS3 layout, pressure, sensors, high precision, actuators
            } else if (on) { q[12+2*i]=0x05; q[13+2*i]=0x4c; q[266+2*i]=0x02; q[267+2*i]=0x68; q[520+i]=(uint8_t)status; }
            s->pad_seen=(s->pad_seen&~(1u<<i))|(unsigned)on<<i;
        }
        ppu_write32(c,a+4,now);
        return reply(c,0);
    }
    if (a>=127) return reply(c,PAD_ERROR+2);
    if (a>=most) return reply(c,PAD_ERROR+7);
    unsigned port=(unsigned)a;
    int on=pad_state(s,port,&p);
    switch (id) {
    case PAD_READ: case H_CELLPADGETDATAEXTRA: {
        uint64_t out=id==PAD_READ?b:g[5];
        if (!on) return reply(c,PAD_ERROR+7);
        if (!pointer(c,out,132,4)) return PPU_BAD_ADDRESS;
        if (id==H_CELLPADGETDATAEXTRA && b) { if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS; ppu_write32(c,b,0); }
        uint8_t *q=ppu_at(c,out,132);
        memset(q,0,132); ppu_dirty(c,out,132);
        unsigned length=s->pad_setting[port]&2?24:s->pad_setting[port]&4?24:8;
        ppu_write32(c,out,length);
        put_half(q,1,0x70|length/2);
        put_half(q,2,p.buttons>>8);          // left down right up start R3 L3 select
        put_half(q,3,p.buttons&255);         // square cross circle triangle R1 L1 R2 L2
        for (unsigned i=0;i<4;i++) put_half(q,4+i,p.sticks>>(24-8*i)&255);
        if (length>8) {
            // Pressure order: right left up down triangle circle cross square L1 R1 L2 R2
            static const uint8_t bit[]={13,15,12,14,4,5,6,7,2,3,0,1};
            for (unsigned i=0;i<12;i++) put_half(q,8+i,p.pressure[i]?p.pressure[i]:p.buttons>>bit[i]&1?255:0);
            for (unsigned i=0;i<4;i++) put_half(q,20+i,p.sensor[i]?p.sensor[i]:i==3?512:i==1?399:512);
        }
        ++s->report->polls;
        return reply(c,0);
    }
    case H_CELLPADCLEARBUF: return reply(c,on?0:PAD_ERROR+7);
    case H_CELLPADSETACTDIRECT: { // small motor on/off, large motor strength
        if (!on) return reply(c,PAD_ERROR+7);
        const uint8_t *q=ppu_at(c,b,8);
        if (!b || !q) return PPU_BAD_ADDRESS;
        if (s->io && s->io->rumble) s->io->rumble(s->io->user,port,q[0]&1,q[1]);
        ++s->report->rumbles;
        return reply(c,0);
    }
    case H_CELLPADSETPORTSETTING: s->pad_setting[port]=(uint32_t)b; return reply(c,0);
    case H_CELLPADGETCAPABILITYINFO:
        if (!on) return reply(c,PAD_ERROR+7);
        if (!pointer(c,b,128,4)) return PPU_BAD_ADDRESS;
        memset(ppu_at(c,b,128),0,128); ppu_dirty(c,b,128);
        ppu_write32(c,b,0x1f);
        return reply(c,0);
    case H_CELLPADINFOPRESSMODE: case H_CELLPADINFOSENSORMODE: g[3]=on; return on?PPU_OK:reply(c,PAD_ERROR+7);
    case H_CELLPADSETPRESSMODE: case H_CELLPADSETSENSORMODE: {
        uint32_t bit=id==H_CELLPADSETPRESSMODE?2:4;
        if (b>1) return reply(c,PAD_ERROR+2);
        s->pad_setting[port]=b?s->pad_setting[port]|bit:s->pad_setting[port]&~bit;
        return reply(c,0);
    }
    default: return PPU_UNSUPPORTED;
    }
}
// Keyboards and mice are reported as absent.
static PpuStatus input_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11],mouse=id>=H_CELLMOUSEINIT && id<=H_CELLMOUSEEND,*ready=mouse?&s->mouse_ready:&s->keyboard_ready;
    uint32_t base=mouse?0x80121200u:0x80121000u;
    switch (id) {
    case H_CELLKBINIT: case H_CELLMOUSEINIT:
        if (*ready) return reply(c,base+3);
        if (!g[3] || g[3]>127) return reply(c,base+2);
        *ready=(unsigned)g[3];
        return reply(c,0);
    case H_CELLKBEND: case H_CELLMOUSEEND: if (!*ready) return reply(c,base+4); *ready=0; return reply(c,0);
    default: {
        unsigned size=mouse?12+127*5:12+127;
        if (!*ready) return reply(c,base+4);
        if (!pointer(c,g[3],size,4)) return PPU_BAD_ADDRESS;
        memset(ppu_at(c,g[3],size),0,size); ppu_dirty(c,g[3],size);
        ppu_write32(c,g[3],*ready);
        return reply(c,0);
    }
    }
}
