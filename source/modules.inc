// SPDX-License-Identifier: MIT
// System utility modules: game data, message dialogs, clocks, network state
// and audio output configuration.
#define GAME_PARAM 0x8002cb04u
static const uint8_t *sfo_find(const uint8_t *p,size_t n,const char *key,unsigned *type,unsigned *length) {
    #define LE32(o) ((uint32_t)p[o]|(uint32_t)p[(o)+1]<<8|(uint32_t)p[(o)+2]<<16|(uint32_t)p[(o)+3]<<24)
    if (n<20 || memcmp(p,"\0PSF",4)) return NULL;
    uint32_t keys=LE32(8),data=LE32(12),count=LE32(16);
    for (uint32_t i=0;i<count && 20+16*(size_t)i+16<=n;i++) {
        size_t e=20+16*(size_t)i,k=keys+(p[e]|(size_t)p[e+1]<<8),d=data+(size_t)LE32(e+12);
        unsigned len=LE32(e+4);
        if (k>=n || d>=n || len>n-d || !memchr(p+k,0,n-k) || strcmp((const char*)p+k,key)) continue;
        *type=p[e+2]|(unsigned)p[e+3]<<8; *length=len;
        return p+d;
    }
    return NULL;
    #undef LE32
}
static int game_parameter(Session *s,const char *key,char *text,size_t cap,uint32_t *number) {
    if (!s->sfo && !vfs_load(&s->fs,"/dev_bdvd/PS3_GAME/PARAM.SFO",&s->sfo,&s->sfo_size)) return 0;
    unsigned type,length;
    const uint8_t *p=sfo_find(s->sfo,s->sfo_size,key,&type,&length);
    if (!p) return 0;
    if (number) { if (length<4) return 0; *number=(uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; return 1; }
    if (length>=cap) length=(unsigned)cap-1;
    memcpy(text,p,length); text[length]=0;
    return 1;
}
static PpuStatus game_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    static const struct { uint8_t id; const char *key; } strings[]={{0,"TITLE"},{1,"TITLE_00"},{2,"TITLE_01"},{3,"TITLE_02"},{4,"TITLE_03"},{5,"TITLE_04"},{6,"TITLE_05"},
        {100,"TITLE_ID"},{101,"VERSION"},{106,"APP_VER"}},numbers[]={{102,"PARENTAL_LEVEL"},{103,"RESOLUTION"},{104,"SOUND_FORMAT"}};
    char text[256];
    uint32_t v;
    switch (g[11]) {
    case H_CELLGAMEBOOTCHECK: { // type, attributes, size, directory name
        if (!pointer(c,g[3],4,4) || (g[4] && !pointer(c,g[4],4,4)) || (g[5] && !pointer(c,g[5],12,4))) return PPU_BAD_ADDRESS;
        ppu_write32(c,g[3],1); // disc
        if (g[4]) ppu_write32(c,g[4],0);
        if (g[5]) { ppu_write32(c,g[5],0x100000); ppu_write32(c,g[5]+4,0xffffffff); ppu_write32(c,g[5]+8,4); } // 1 GiB free, size not calculated
        if (g[6]) { text[0]=0; game_parameter(s,"TITLE_ID",text,32,NULL); if (!guest_store(c,g[6],text,strlen(text)+1)) return PPU_BAD_ADDRESS; }
        s->game_checked=1;
        return reply(c,0);
    }
    case H_CELLGAMEPATCHCHECK: return reply(c,0x8002cb07u); // no patch installed
    case H_CELLGAMEDATACHECK: { // type, directory, size
        const char *name=(const char*)ppu_at(c,g[4],1);
        if (!name) return PPU_BAD_ADDRESS;
        if (g[5] && pointer(c,g[5],12,4)) { ppu_write32(c,g[5],0x100000); ppu_write32(c,g[5]+4,0); ppu_write32(c,g[5]+8,4); }
        return reply(c,2); // the directory does not exist
    }
    case H_CELLGAMECONTENTPERMIT: {
        static const char content[]="/dev_bdvd/PS3_GAME",user[]="/dev_bdvd/PS3_GAME/USRDIR";
        if (!s->game_checked) return reply(c,GAME_PARAM+2);
        if (!guest_store(c,g[3],content,sizeof content) || !guest_store(c,g[4],user,sizeof user)) return PPU_BAD_ADDRESS;
        return reply(c,0);
    }
    case H_CELLGAMEGETPARAMINT:
        if (!pointer(c,g[4],4,4)) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<3;i++) if (numbers[i].id==g[3]) {
            if (!game_parameter(s,numbers[i].key,NULL,0,&v)) return reply(c,0x8002cb05u);
            ppu_write32(c,g[4],v); return reply(c,0);
        }
        return reply(c,0x8002cb06u);
    case H_CELLGAMEGETPARAMSTRING:
        if (!g[4] || !g[5]) return reply(c,GAME_PARAM);
        for (unsigned i=0;i<sizeof strings/sizeof *strings;i++) if (strings[i].id==g[3]) {
            if (!game_parameter(s,strings[i].key,text,sizeof text,NULL)) return reply(c,0x8002cb05u);
            size_t n=strlen(text)+1;
            if (n>(uint32_t)g[5]) { n=(uint32_t)g[5]; text[n-1]=0; }
            return guest_store(c,g[4],text,n)?reply(c,0):PPU_BAD_ADDRESS;
        }
        return reply(c,0x8002cb06u);
    case H_CELLGAMEGETSIZEKB: if (!pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS; ppu_write32(c,g[3],0); return reply(c,0);
    default: return PPU_UNSUPPORTED;
    }
}

// Callbacks that cellSysutilCheckCallback delivers on the calling thread.
static void sysutil_post(Session *s,uint32_t opd,uint32_t a,uint32_t b,uint32_t d) {
    if (opd && s->posted_count<POSTED) s->posted[s->posted_count++]=(Posted){opd,{a,b,d,0,0}};
}
static void dialog_ask(Session *s) {
    if (!s->dialog || s->dialog_type&0x3000 || !s->io || !s->io->dialog) return; // progress bars have no buttons
    int answer=s->io->dialog(s->io->user,s->dialog_type,s->dialog_text);
    if (answer>=0) { s->dialog=0; sysutil_post(s,s->dialog_callback,(uint32_t)answer,s->dialog_argument,0); }
}
static PpuStatus sysutil_deliver(Ppu *c,Session *s) {
    dialog_ask(s);
    if (!s->posted_count) return reply(c,0);
    Posted p=s->posted[0];
    memmove(s->posted,s->posted+1,--s->posted_count*sizeof *s->posted);
    for (unsigned i=0;i<5;i++) c->gpr[3+i]=p.argument[i];
    return guest_call(c,s,p.opd,CB_MODULE,0,0);
}
static PpuStatus dialog_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_CELLMSGDIALOGOPEN: case H_CELLMSGDIALOGOPENERRORCODE: case H_CELLMSGDIALOGOPEN2: { // type or code, text, callback, user data
        int code=g[11]==H_CELLMSGDIALOGOPENERRORCODE;
        uint32_t call=(uint32_t)(code?g[4]:g[5]),data=(uint32_t)(code?g[5]:g[6]),type=code?0x10:(uint32_t)g[3]; // an error with an OK button
        const uint8_t *p=code?NULL:ppu_at(c,g[4],1);
        if (!code && (!g[4] || !p)) return reply(c,0x8002b301u);
        if (!s->io || !s->io->dialog) return PPU_UNSUPPORTED; // nobody can answer
        if (s->dialog) return reply(c,0x8002b102u);
        char text[513]; unsigned n=0;
        if (code) n=(unsigned)snprintf(text,sizeof text,"An error has occurred.\n(%08x)",(unsigned)g[3]);
        else while (n<512 && (p=ppu_at(c,g[4]+n,1)) && *p) text[n++]=(char)*p;
        text[n]=0;
        s->dialog=1; s->dialog_callback=call; s->dialog_argument=data;
        // Asked now and again with every cellSysutilCheckCallback until the player answers or the title closes it.
        s->dialog_type=type; snprintf(s->dialog_text,sizeof s->dialog_text,"%s",text);
        dialog_ask(s);
        ++s->report->dialogs;
        return reply(c,0);
    }
    case H_CELLMSGDIALOGCLOSE: case H_CELLMSGDIALOGABORT:
        if (!s->dialog) return reply(c,0x8002b302u);
        s->dialog=0;
        if (g[11]==H_CELLMSGDIALOGCLOSE) sysutil_post(s,s->dialog_callback,0xffffffffu,s->dialog_argument,0); // no button
        return reply(c,0);
    default: return s->dialog?reply(c,0):reply(c,0x8002b302u); // progress bar text and position
    }
}

// cellRtc ticks count microseconds from year one.
#define RTC_EPOCH UINT64_C(62135596800000000)
static const uint8_t month_days[]={31,28,31,30,31,30,31,31,30,31,30,31};
static int leap(unsigned y) { return (y%4==0 && y%100) || y%400==0; }
static unsigned days_in(unsigned y,unsigned m) { return m==2 && leap(y)?29u:month_days[m-1]; }
static uint64_t rtc_days(unsigned y) { --y; return (uint64_t)y*365+y/4-y/100+y/400; }
static void rtc_split(uint64_t tick,uint32_t out[7]) {
    uint64_t day=tick/UINT64_C(86400000000),rest=tick%UINT64_C(86400000000);
    unsigned y=(unsigned)(day*400/146097)+1,m=1;
    while (rtc_days(y+1)<=day) ++y;
    while (rtc_days(y)>day) --y;
    unsigned d=(unsigned)(day-rtc_days(y));
    while (d>=days_in(y,m)) d-=days_in(y,m++);
    out[0]=y; out[1]=m; out[2]=d+1; out[3]=(uint32_t)(rest/UINT64_C(3600000000)); out[4]=(uint32_t)(rest/60000000%60); out[5]=(uint32_t)(rest/1000000%60); out[6]=(uint32_t)(rest%1000000);
}
static int rtc_join(const uint32_t in[7],uint64_t *tick) {
    if (!in[0] || in[0]>9999 || !in[1] || in[1]>12 || !in[2] || in[2]>days_in(in[0],in[1]) || in[3]>23 || in[4]>59 || in[5]>59 || in[6]>999999) return 0;
    uint64_t day=rtc_days(in[0])+in[2]-1;
    for (unsigned m=1;m<in[1];m++) day+=days_in(in[0],m);
    *tick=((day*24+in[3])*60+in[4])*UINT64_C(60000000)+in[5]*UINT64_C(1000000)+in[6];
    return 1;
}
static int rtc_read(Ppu *c,uint64_t at,uint32_t v[7]) {
    const uint8_t *p=pointer(c,at,16,4)?ppu_at(c,at,16):NULL;
    if (!p) return 0;
    for (unsigned i=0;i<6;i++) v[i]=(uint32_t)p[2*i]<<8|p[2*i+1];
    v[6]=get32(c,at+12);
    return 1;
}
static void rtc_write(Ppu *c,uint64_t at,const uint32_t v[7]) {
    uint8_t b[16];
    for (unsigned i=0;i<6;i++) { b[2*i]=(uint8_t)(v[i]>>8); b[2*i+1]=(uint8_t)v[i]; }
    for (unsigned i=0;i<4;i++) b[12+i]=(uint8_t)(v[6]>>(24-8*i));
    guest_store(c,at,b,16);
}
static uint64_t get64(const Ppu *c,uint64_t a) { return (uint64_t)get32(c,a)<<32|get32(c,a+4); }
static PpuStatus rtc_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,t;
    uint32_t v[7];
    unsigned id=(unsigned)g[11];
    (void)s;
    switch (id) {
    case H_CELLRTCGETCURRENTTICK: case H_CELLRTCGETCURRENTCLOCK: case H_CELLRTCGETCURRENTCLOCKLOCALTIME: {
        PlatformTime n=platform_wall_time();
        t=RTC_EPOCH+n.seconds*1000000+n.nanoseconds/1000;
        if (id==H_CELLRTCGETCURRENTTICK) { if (!pointer(c,g[3],8,8)) return PPU_BAD_ADDRESS; put64(c,(uint32_t)g[3],t); return reply(c,0); }
        if (id==H_CELLRTCGETCURRENTCLOCK) t+=(uint64_t)((int64_t)(int32_t)g[4]*60000000); // minutes from UTC
        rtc_split(t,v);
        if (!pointer(c,g[3],16,4)) return PPU_BAD_ADDRESS;
        rtc_write(c,g[3],v);
        return reply(c,0);
    }
    case H_CELLRTCGETTICK:
        if (!rtc_read(c,g[3],v) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        if (!rtc_join(v,&t)) return reply(c,0x80010604u);
        put64(c,(uint32_t)g[4],t); return reply(c,0);
    case H_CELLRTCSETTICK:
        if (!pointer(c,g[3],16,4) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        rtc_split(get64(c,g[4]),v); rtc_write(c,g[3],v); return reply(c,0);
    case H_CELLRTCCOMPARETICK: {
        if (!pointer(c,g[3],8,8) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        uint64_t a=get64(c,g[3]),b=get64(c,g[4]);
        g[3]=(uint64_t)(int64_t)((a>b)-(a<b)); return PPU_OK;
    }
    case H_CELLRTCCONVERTLOCALTIMETOUTC: case H_CELLRTCCONVERTUTCTOLOCALTIME: // the emulated console runs on UTC
        if (!pointer(c,g[3],8,8) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        put64(c,(uint32_t)g[4],get64(c,g[3])); return reply(c,0);
    case H_CELLRTCISLEAPYEAR: g[3]=(uint64_t)leap((unsigned)g[3]); return PPU_OK;
    case H_CELLRTCGETDAYSINMONTH: if (!g[4] || g[4]>12) return reply(c,0x80010622u); g[3]=days_in((unsigned)g[3],(unsigned)g[4]); return PPU_OK;
    case H_CELLRTCGETDAYOFWEEK: {
        uint32_t d[7]={(uint32_t)g[3],(uint32_t)g[4],(uint32_t)g[5],0,0,0,0};
        if (!rtc_join(d,&t)) return reply(c,0x80010622u);
        g[3]=(t/UINT64_C(86400000000)+1)%7; return PPU_OK;
    }
    case H_CELLRTCGETTIME_T:
        if (!rtc_read(c,g[3],v) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        if (!rtc_join(v,&t)) return reply(c,0x80010604u);
        put64(c,(uint32_t)g[4],t<RTC_EPOCH?0:(t-RTC_EPOCH)/1000000); return reply(c,0);
    case H_CELLRTCSETTIME_T:
        if (!pointer(c,g[3],16,4)) return PPU_BAD_ADDRESS;
        rtc_split(RTC_EPOCH+g[4]*1000000,v); rtc_write(c,g[3],v); return reply(c,0);
    default: { // cellRtcTickAdd*: destination, source, amount
        static const struct { unsigned id; uint64_t unit; } units[]={{H_CELLRTCTICKADDTICKS,1},{H_CELLRTCTICKADDMICROSECONDS,1},{H_CELLRTCTICKADDSECONDS,1000000},{H_CELLRTCTICKADDMINUTES,60000000},
            {H_CELLRTCTICKADDHOURS,UINT64_C(3600000000)},{H_CELLRTCTICKADDDAYS,UINT64_C(86400000000)},{H_CELLRTCTICKADDWEEKS,UINT64_C(604800000000)}};
        if (!pointer(c,g[3],8,8) || !pointer(c,g[4],8,8)) return PPU_BAD_ADDRESS;
        int64_t n=id==H_CELLRTCTICKADDHOURS || id==H_CELLRTCTICKADDDAYS || id==H_CELLRTCTICKADDWEEKS?(int64_t)(int32_t)g[5]:(int64_t)g[5];
        for (unsigned i=0;i<sizeof units/sizeof *units;i++) if (units[i].id==id) { put64(c,(uint32_t)g[3],get64(c,g[4])+(uint64_t)n*units[i].unit); return reply(c,0); }
        return PPU_UNSUPPORTED;
    }
    }
}
// The console is presented as offline.
static PpuStatus network_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_CELLNETCTLINIT: if (s->network) return reply(c,0x80130102u); s->network=1; return reply(c,0);
    case H_CELLNETCTLTERM: s->network=0; return PPU_OK;
    }
    if (!s->network) return reply(c,0x80130101u);
    switch (g[11]) {
    case H_CELLNETCTLGETSTATE: if (!pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS; ppu_write32(c,g[3],0); return reply(c,0);
    case H_CELLNETCTLGETINFO: return reply(c,0x80130106u); // not connected
    case H_CELLNETCTLADDHANDLER: if (!pointer(c,g[5],4,4)) return PPU_BAD_ADDRESS; ppu_write32(c,g[5],++s->network&3); return reply(c,0);
    default: return reply(c,0); // removing a handler that never fires
    }
}
static PpuStatus output_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_CELLAUDIOOUTGETNUMBEROFDEVICE: case H_CELLVIDEOOUTGETNUMBEROFDEVICE: g[3]=g[3]==0; return PPU_OK;
    case H_CELLAUDIOOUTGETSOUNDAVAILABILITY: g[3]=!g[3] && !g[4] && g[5]&4?2:0; return PPU_OK; // LPCM 48 kHz stereo
    case H_CELLAUDIOOUTGETSOUNDAVAILABILITY2: g[3]=!g[3] && !g[4] && g[5]&4 && g[6]==2?2:0; return PPU_OK;
    case H_CELLAUDIOOUTGETSTATE: { // enabled, encoder LPCM, downmixer none, sound mode
        static const uint8_t state[16]={0,0,0,0,0,0,0,0,0,2,4,0,0,0,0,1};
        if (!pointer(c,g[5],16,4)) return PPU_BAD_ADDRESS;
        guest_store(c,g[5],state,16); return reply(c,0);
    }
    case H_CELLAUDIOOUTGETCONFIGURATION: {
        static const uint8_t config[16]={2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
        if (!pointer(c,g[4],16,4)) return PPU_BAD_ADDRESS;
        guest_store(c,g[4],config,16); return reply(c,0);
    }
    case H_CELLAUDIOOUTCONFIGURE: { // two channels, or a downmix to them
        const uint8_t *p=ppu_at(c,g[4],16);
        if (!p) return PPU_BAD_ADDRESS;
        return reply(c,p[0]==2 || (p[0]>2 && be32(p+4))?0:0x8002b249u);
    }
    case H_CELLVIDEOOUTGETCONFIGURATION: {
        if (g[3]) return reply(c,VIDEO_NO_OUTPUT);
        uint8_t config[16]={s->video_mode,0,2};
        uint32_t width=0;
        for (unsigned i=0;i<8;i++) if (modes[i][0]==s->video_mode) width=modes[i][1];
        config[4]=(uint8_t)(width*4>>24); config[5]=(uint8_t)(width*4>>16); config[6]=(uint8_t)(width*4>>8); config[7]=(uint8_t)(width*4);
        if (!pointer(c,g[4],16,4)) return PPU_BAD_ADDRESS;
        guest_store(c,g[4],config,16); return reply(c,0);
    }
    default: return PPU_UNSUPPORTED;
    }
}
