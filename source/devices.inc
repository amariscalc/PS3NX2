// SPDX-License-Identifier: MIT
// Peripherals that a Switch does not have (PlayStation Eye, Move) answer as an empty port does, the rest of the
// keyboard and mouse libraries, the on-screen keyboard and the extended output settings.
#define CAMERA_ERROR 0x80140800u
#define GEM_ERROR 0x80121800u
static PpuStatus camera_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_CELLCAMERAINIT: if (s->camera) return reply(c,CAMERA_ERROR+1); s->camera=1; return reply(c,0);
    case H_CELLCAMERAEND: if (!s->camera) return reply(c,CAMERA_ERROR+3); s->camera=0; return reply(c,0);
    case H_CELLCAMERAISATTACHED: case H_CELLCAMERAISAVAILABLE: case H_CELLCAMERAISOPEN: case H_CELLCAMERAISSTARTED: return reply(c,0);
    }
    if (!s->camera) return reply(c,CAMERA_ERROR+3);
    switch (g[11]) {
    case H_CELLCAMERASETNOTIFYEVENTQUEUE: case H_CELLCAMERAREMOVENOTIFYEVENTQUEUE: case H_CELLCAMERASETNOTIFYEVENTQUEUE2: case H_CELLCAMERAREMOVENOTIFYEVENTQUEUE2: return reply(c,0); // nothing will ever be attached
    }
    if (g[3]) return reply(c,CAMERA_ERROR+4); // one camera port
    switch (g[11]) {
    case H_CELLCAMERAGETTYPE: case H_CELLCAMERAOPENEX: case H_CELLCAMERAGETBUFFERSIZE: case H_CELLCAMERAGETDEVICEGUID:
        if (!g[4]) return reply(c,CAMERA_ERROR+4);
        return reply(c,CAMERA_ERROR+7); // device not found
    default: return reply(c,CAMERA_ERROR+6); // not open
    }
}
static PpuStatus gem_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11];
    if (id==H_CELLGEMGETMEMORYSIZE) return (int32_t)g[3]<1 || (int32_t)g[3]>4?reply(c,GEM_ERROR+4):reply(c,g[3]<=2?0x120000:0x140000);
    if (id==H_CELLGEMINIT) {
        if (s->gem) return reply(c,GEM_ERROR+2);
        if (!g[3]) return reply(c,GEM_ERROR+4);
        if (!pointer(c,g[3],24,4)) return PPU_BAD_ADDRESS;
        uint32_t most=get32(c,g[3]+4);
        if (!get32(c,g[3]+12) || !most || most>4) return reply(c,GEM_ERROR+4);
        s->gem=most;
        return reply(c,0);
    }
    if (!s->gem) return reply(c,GEM_ERROR+3);
    switch (id) {
    case H_CELLGEMEND: s->gem=0; s->gem_busy=0; return reply(c,0);
    case H_CELLGEMGETINFO:
        if (!g[3]) return reply(c,GEM_ERROR+4);
        if (!pointer(c,g[3],40,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,g[3],s->gem);
        for (unsigned i=1;i<10;i++) ppu_write32(c,g[3]+4*i,0); // none connected
        return reply(c,0);
    // Image work pairs up even though no picture arrives.
    case H_CELLGEMUPDATESTART: if (s->gem_busy&1) return reply(c,GEM_ERROR+6); s->gem_busy|=1; return reply(c,g[3]?0:6);
    case H_CELLGEMUPDATEFINISH: if (!(s->gem_busy&1)) return reply(c,GEM_ERROR+7); s->gem_busy&=~1u; return reply(c,6); // no video
    case H_CELLGEMPREPARECAMERA: return (int32_t)g[3]<40 || (int32_t)g[3]>511?reply(c,GEM_ERROR+4):reply(c,0);
    case H_CELLGEMENABLECAMERAPITCHANGLECORRECTION: return reply(c,0);
    case H_CELLGEMPREPAREVIDEOCONVERT: return reply(c,g[3]?0:GEM_ERROR+4);
    case H_CELLGEMCONVERTVIDEOSTART: if (s->gem_busy&2) return reply(c,GEM_ERROR+8); if (!g[3]) return reply(c,GEM_ERROR+4); s->gem_busy|=2; return reply(c,0);
    case H_CELLGEMCONVERTVIDEOFINISH: if (!(s->gem_busy&2)) return reply(c,GEM_ERROR+9); s->gem_busy&=~2u; return reply(c,0);
    case H_CELLGEMGETCAMERASTATE: return reply(c,g[3]?6:GEM_ERROR+4); // no video
    case H_CELLGEMGETALLTRACKABLEHUES: {
        uint8_t *p=ppu_at(c,g[3],360);
        if (!g[3]) return reply(c,GEM_ERROR+4);
        if (!p) return PPU_BAD_ADDRESS;
        memset(p,0,360); ppu_dirty(c,g[3],360); // nothing can be tracked without a picture
        return reply(c,0);
    }
    case H_CELLGEMHSVTORGB: { // degrees, saturation, value
        double h=c->fpr[1],sat=c->fpr[2],v=c->fpr[3];
        if (!(h>=0 && h<360) || !(sat>=0 && sat<=1) || !(v>=0 && v<=1) || !pointer(c,g[6],4,4) || !pointer(c,g[7],4,4) || !pointer(c,g[8],4,4)) return reply(c,GEM_ERROR+4);
        double x=h/60,f=x-(int)x,p=v*(1-sat),q=v*(1-sat*f),t=v*(1-sat*(1-f));
        const double out[6][3]={{v,t,p},{q,v,p},{p,v,t},{p,q,v},{t,p,v},{v,p,q}};
        for (unsigned i=0;i<3;i++) { float r=(float)out[(int)x][i]; uint32_t w; memcpy(&w,&r,4); ppu_write32(c,g[6+i],w); }
        return reply(c,0);
    }
    case H_CELLGEMTRACKHUES:
        if (!g[3]) return reply(c,GEM_ERROR+4);
        if (!pointer(c,g[3],16,4) || (g[4] && !pointer(c,g[4],16,4))) return PPU_BAD_ADDRESS;
        if (g[4]) for (unsigned i=0;i<4;i++) ppu_write32(c,g[4]+4*i,get32(c,g[3]+4*i));
        return reply(c,0);
    }
    if (g[3]>=4) return reply(c,GEM_ERROR+4);
    return reply(c,1); // not connected
}
static PpuStatus input_port_call(Ppu *c,Session *s) { // calls that name one keyboard or mouse
    uint64_t *g=c->gpr;
    unsigned mouse=(unsigned)g[11]>=H_CELLMOUSECLEARBUF && (unsigned)g[11]<=H_CELLMOUSEGETRAWDATA;
    uint32_t base=mouse?0x80121200u:0x80121000u;
    if (!(mouse?s->mouse_ready:s->keyboard_ready)) return reply(c,base+4);
    if (g[3]>=127) return reply(c,base+2);
    if ((g[11]==H_CELLKBREAD || g[11]==H_CELLMOUSEGETDATA || g[11]==H_CELLMOUSEGETDATALIST || g[11]==H_CELLMOUSEGETRAWDATA) && !g[4]) return reply(c,base+2);
    return reply(c,base+7); // no device in that port
}
// System events go to every callback that a title registered.
static void sysutil_event(Session *s,uint32_t status) { for (unsigned i=0;i<4;i++) sysutil_post(s,s->sysutil[i],status,0,s->sysutil_data[i]); }
#define OSK_ERROR 0x8002b500u
static PpuStatus osk_result(Ppu *c,Session *s,uint64_t at) { // result, length, text
    if (!pointer(c,at,12,4)) return PPU_BAD_ADDRESS;
    uint32_t text=get32(c,at+8),n=s->osk.length;
    ppu_write32(c,at,s->osk.result);
    if (text && s->osk.result==0) {
        uint8_t raw[2*(OSK_TEXT+1)];
        for (unsigned i=0;i<=n;i++) { unsigned v=i<n?s->osk.text[i]:0; raw[2*i]=(uint8_t)(v>>8); raw[2*i+1]=(uint8_t)v; }
        if (!guest_store(c,text,raw,2*(n+1))) return PPU_BAD_ADDRESS;
    }
    ppu_write32(c,at+4,s->osk.result?0:n);
    return PPU_OK;
}
static PpuStatus osk_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_CELLOSKDIALOGLOADASYNC: { // container, dialog, field{message, start text, longest}
        if (!g[4] || !g[5]) return reply(c,OSK_ERROR+4);
        if (!pointer(c,g[4],20,4) || !pointer(c,g[5],12,4)) return PPU_BAD_ADDRESS;
        uint32_t most=get32(c,g[5]+8),start=get32(c,g[5]+4),message=get32(c,g[5]);
        if (most>OSK_TEXT) return reply(c,OSK_ERROR+4);
        if (s->osk.open || s->dialog) return reply(c,OSK_ERROR+1);
        if (!s->io || !s->io->keyboard) return PPU_UNSUPPORTED; // nobody can type
        uint16_t say[OSK_TEXT+1]={0};
        unsigned n=0;
        for (const uint8_t *p;message && n<OSK_TEXT && (p=ppu_at(c,message+2*n,2)) && (p[0]|p[1]);n++) say[n]=(uint16_t)(p[0]<<8|p[1]);
        for (n=0;n<most;n++) { const uint8_t *p=start?ppu_at(c,start+2*n,2):NULL; if (!p || !(p[0]|p[1])) break; s->osk.text[n]=(uint16_t)(p[0]<<8|p[1]); }
        s->osk.text[n]=0;
        s->osk.open=1;
        sysutil_event(s,0x502); // loaded
        int ok=s->io->keyboard(s->io->user,say,s->osk.text,most); // host text input, as message dialogs
        s->osk.text[most]=0;
        for (n=0;s->osk.text[n];) n++;
        s->osk.length=ok?n:0; s->osk.result=!ok?1:n?0:3; // cancelled, no text
        ++s->report->dialogs;
        sysutil_event(s,ok?0x503:0x506);
        return reply(c,0);
    }
    case H_CELLOSKDIALOGUNLOADASYNC: case H_CELLOSKDIALOGGETINPUTTEXT: {
        if (!g[3]) return reply(c,OSK_ERROR+4);
        if (!s->osk.open) return reply(c,OSK_ERROR+3);
        PpuStatus rc=osk_result(c,s,g[3]);
        if (rc!=PPU_OK) return rc;
        if (g[11]==H_CELLOSKDIALOGUNLOADASYNC) { s->osk.open=0; sysutil_event(s,0x504); }
        return reply(c,0);
    }
    case H_CELLOSKDIALOGABORT: if (!s->osk.open) return reply(c,OSK_ERROR+3); s->osk.result=2; return reply(c,0);
    default: return reply(c,0); // looks: layout, position, languages
    }
}
static PpuStatus avconf_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_CELLVIDEOOUTGETGAMMA: case H_CELLVIDEOOUTGETSCREENSIZE:
        if (!g[4]) return reply(c,VIDEO_ILLEGAL);
        if (g[3]) return reply(c,VIDEO_NO_OUTPUT);
        if (g[11]==H_CELLVIDEOOUTGETSCREENSIZE) return reply(c,0x8002b228u); // not set
        if (!pointer(c,g[4],4,4)) return PPU_BAD_ADDRESS;
        { float v=s->gamma?s->gamma:1.0f; uint32_t w; memcpy(&w,&v,4); ppu_write32(c,g[4],w); }
        return reply(c,0);
    case H_CELLVIDEOOUTSETGAMMA: {
        float v=(float)c->fpr[1];
        if (!(v>=0.8f && v<=1.2f)) return reply(c,VIDEO_RANGE);
        if (g[3]) return reply(c,VIDEO_NO_OUTPUT);
        s->gamma=v;
        return reply(c,0);
    }
    case H_CELLAUDIOINGETAVAILABLEDEVICEINFO: { // no microphones
        uint32_t n=(uint32_t)g[3];
        if (n>16 || !g[4]) return reply(c,0x8002b262u);
        if (n && !pointer(c,g[4],0xe0*n,1)) return PPU_BAD_ADDRESS;
        for (uint32_t i=0;i<n;i++) { uint8_t *p=ppu_at(c,g[4]+0xe0*i,0xe0); memset(p,0,0xe0); p[1]=p[2]=0; p[3]=0xff; ppu_dirty(c,(uint32_t)g[4]+0xe0*i,0xe0); }
        return reply(c,0);
    }
    case H_CELLAUDIOOUTGETAVAILABLEDEVICEINFO: return (uint32_t)g[3]>16 || !g[4]?reply(c,0x8002b242u):reply(c,0);
    default: return reply(c,0x8002b264u); // microphone calls: device not found
    }
}
