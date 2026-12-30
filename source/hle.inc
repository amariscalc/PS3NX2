// SPDX-License-Identifier: MIT
// Host implementation of the runtime library (sysPrxForUser), cellSysmodule and
// the parts of cellSysutil a title queries before it starts drawing. Semantics
// follow RPCS3's sysPrxForUser modules at the pinned revision.
enum { CB_ONCE=1, CB_MODULE, CB_SAVE, CB_TROPHY };
static PpuStatus trophy_registered(Ppu *,Session *,uint32_t context,uint32_t handle);
static PpuStatus save_returned(Ppu *,Session *);

static const char *guest_string(const Ppu *c,uint64_t a) {
    // Strings may not cross the end of their region.
    for (size_t n=0;n<65536;n++) {
        const uint8_t *p=ppu_at(c,a,n+1);
        if (!p) return NULL;
        if (!p[n]) return (const char *)p;
    }
    return NULL;
}
static int guest_store(Ppu *c,uint64_t a,const void *data,size_t n) {
    uint8_t *p=ppu_at(c,a,n);
    if (n && !p) return 0;
    memcpy(p,data,n);
    ppu_dirty(c,a,n);
    return 1;
}
static void tty_text(Session *s,const char *text,size_t n) {
    if (s->io && s->io->tty && n) s->io->tty(s->io->user,text,n);
    GuestReport *r=s->report;
    size_t room=sizeof r->tty-1-r->length;
    for (size_t i=0;i<n && i<room;i++) {
        unsigned ch=(uint8_t)text[i];
        r->tty[r->length++]=ch=='\n' || (ch>=32 && ch<127)?(char)ch:'.';
    }
    r->tty[r->length]=0;
}

// printf family. Variadic arguments occupy the parameter save area in order,
// with the first eight doublewords passed in r3 to r10.
typedef struct { Ppu *c; unsigned index; uint32_t list; } Arguments;
static uint64_t next_argument(Arguments *a) {
    uint32_t at;
    if (a->list) { at=a->list; a->list+=8; }
    else if (a->index<8) return a->c->gpr[3+a->index++];
    else at=(uint32_t)a->c->gpr[1]+48+8*a->index++;
    return (uint64_t)get32(a->c,at)<<32|get32(a->c,(uint64_t)at+4);
}
static int format_text(Ppu *c,const char *f,Arguments *a,char *out,size_t cap) {
    size_t n=0;
    #define PUT(ch) do { if (n+1<cap) out[n]=(char)(ch); ++n; } while (0)
    while (*f) {
        if (*f!='%') { PUT(*f++); continue; }
        char spec[48]="%",piece[512];
        unsigned k=1,longs=0,shorts=0;
        ++f;
        while (*f && strchr("-+ #0",*f) && k<8) spec[k++]=*f++;
        for (unsigned part=0;part<2;part++) {
            if (part) { if (*f!='.') break; spec[k++]=*f++; }
            if (*f=='*') {
                int v=(int32_t)next_argument(a);
                if (v>256) v=256;
                if (v< -256) v=-256;
                k+=(unsigned)snprintf(spec+k,8,"%d",v);
                ++f;
            } else {
                unsigned v=0,any=0;
                while (*f>='0' && *f<='9') { v=v*10+(unsigned)(*f++-'0'); any=1; if (v>256) v=256; }
                if (any) k+=(unsigned)snprintf(spec+k,8,"%u",v);
            }
        }
        for (;*f && strchr("hljztqL",*f);f++) { if (*f=='h') ++shorts; else if (*f=='j' || *f=='q') longs=2; else if (*f=='l') ++longs; }
        char type=*f?*f++:0;
        int len=0;
        switch (type) {
        case '%': PUT('%'); continue;
        case 'c': strcpy(spec+k,"c"); len=snprintf(piece,sizeof piece,spec,(int)(uint8_t)next_argument(a)); break;
        case 's': {
            uint32_t at=(uint32_t)next_argument(a);
            const char *t=at?guest_string(c,at):"(null)";
            if (!t) return -1;
            // Long strings are copied directly when no width or precision applies.
            if (k==1) { while (*t) PUT(*t++); continue; }
            strcpy(spec+k,"s");
            len=snprintf(piece,sizeof piece,spec,t);
            break;
        }
        case 'd': case 'i': {
            int64_t v=(int64_t)next_argument(a);
            if (!longs) v=shorts>1?(int8_t)v:shorts?(int16_t)v:(int32_t)v; // long is 64 bits on LV2
            strcpy(spec+k,"lld"); len=snprintf(piece,sizeof piece,spec,(long long)v); break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            uint64_t v=next_argument(a);
            if (!longs) v=shorts>1?(uint8_t)v:shorts?(uint16_t)v:(uint32_t)v;
            spec[k++]='l'; spec[k++]='l'; spec[k++]=type; spec[k]=0;
            len=snprintf(piece,sizeof piece,spec,(unsigned long long)v); break;
        }
        case 'p': strcpy(spec+k,"llx"); len=snprintf(piece,sizeof piece,spec,(unsigned long long)(uint32_t)next_argument(a)); break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            uint64_t v=next_argument(a);
            double d;
            memcpy(&d,&v,8);
            spec[k++]=type; spec[k]=0;
            len=snprintf(piece,sizeof piece,spec,d); break;
        }
        default: return -1;
        }
        for (int i=0;i<len && i<(int)sizeof piece-1;i++) PUT(piece[i]);
    }
    #undef PUT
    if (cap) out[n<cap?n:cap-1]=0;
    return (int)n;
}
static PpuStatus print_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11];
    int list=id==H_SYS_VPRINTF || id==H_SYS_VSPRINTF || id==H_SYS_VSNPRINTF;
    unsigned fixed=id==H_SYS_SNPRINTF || id==H_SYS_VSNPRINTF?3:id==H_SYS_SPRINTF || id==H_SYS_VSPRINTF?2:1;
    Arguments args={c,fixed,list?(uint32_t)g[3+fixed]:0};
    const char *f=guest_string(c,g[2+fixed]);
    if (!f) return PPU_BAD_ADDRESS;
    char *text=malloc(65536);
    if (!text) return reply(c,E_NOMEM);
    int n=format_text(c,f,&args,text,65536);
    PpuStatus rc=n<0?PPU_BAD_ADDRESS:PPU_OK;
    if (!rc) {
        size_t have=(size_t)n<65535?(size_t)n:65535;
        if (fixed==1) tty_text(s,text,have);
        else {
            size_t cap=fixed==3?(size_t)(g[4]&UINT32_MAX):have+1;
            size_t bytes=have<cap?have:cap?cap-1:0;
            text[bytes]=0;
            if (cap && !guest_store(c,g[3],text,bytes+1)) rc=PPU_BAD_ADDRESS;
        }
        g[3]=(uint64_t)n;
    }
    free(text);
    return rc;
}
static PpuStatus string_call(Ppu *c) {
    uint64_t *g=c->gpr;
    uint32_t a=(uint32_t)g[3];
    uint64_t n=g[5]&UINT32_MAX;
    unsigned id=(unsigned)g[11];
    if (id==H_SYS_TOLOWER || id==H_SYS_TOUPPER) {
        uint32_t ch=(uint32_t)g[3],low=id==H_SYS_TOLOWER?'A':'a';
        if (ch-low<26) ch^=32;
        g[3]=(uint64_t)(int64_t)(int32_t)ch;
        return PPU_OK;
    }
    if (id==H_SYS_MEMCHR) {
        const uint8_t *p=ppu_at(c,a,n),*hit=p && n?memchr(p,(int)(g[4]&255),n):NULL;
        if (n && !p) return PPU_BAD_ADDRESS;
        g[3]=hit?a+(uint32_t)(hit-p):0;
        return PPU_OK;
    }
    const char *x=guest_string(c,a),*y=NULL;
    if (id==H_SYS_STRNCPY || id==H_SYS_STRCPY) x="";
    if (id!=H_SYS_STRLEN && id!=H_SYS_STRCHR && id!=H_SYS_STRRCHR) y=guest_string(c,g[4]);
    else y="";
    if (!x || !y) return PPU_BAD_ADDRESS;
    size_t lx=strlen(x),ly=strlen(y);
    int diff=0;
    switch (id) {
    case H_SYS_STRLEN: g[3]=lx; return PPU_OK;
    case H_SYS_STRCHR: case H_SYS_STRRCHR: {
        const char *p=id==H_SYS_STRCHR?strchr(x,(int)(g[4]&255)):strrchr(x,(int)(g[4]&255));
        g[3]=p?a+(uint32_t)(p-x):0;
        return PPU_OK;
    }
    case H_SYS_STRCMP: diff=strcmp(x,y); break;
    case H_SYS_STRNCMP: diff=strncmp(x,y,n); break;
    case H_SYS_STRNCASECMP: diff=strncasecmp(x,y,n); break;
    case H_SYS_STRCPY: return guest_store(c,a,y,ly+1)?PPU_OK:PPU_BAD_ADDRESS;
    case H_SYS_STRNCPY: {
        uint8_t *p=ppu_at(c,a,n);
        if (n && !p) return PPU_BAD_ADDRESS;
        for (size_t i=0,end=0;i<n;i++) { if (i>=ly) end=1; p[i]=end?0:(uint8_t)y[i]; }
        ppu_dirty(c,a,n);
        return PPU_OK;
    }
    case H_SYS_STRCAT: case H_SYS_STRNCAT: {
        size_t count=id==H_SYS_STRNCAT && ly>n?n:ly;
        return guest_store(c,(uint64_t)a+lx,y,count) && guest_store(c,(uint64_t)a+lx+count,"",1)?PPU_OK:PPU_BAD_ADDRESS;
    }
    default: return PPU_UNSUPPORTED;
    }
    g[3]=(uint64_t)(int64_t)diff;
    return PPU_OK;
}

// Thread-local storage: 0x30 bytes of system area, then the ELF template.
static uint32_t new_tls(Session *s) {
    uint32_t block=heap_alloc(s,s->tls_size+0x30,16);
    if (!block) return 0;
    Ppu *c=&s->threads[0].cpu;
    uint8_t *p=ppu_at(c,block,s->tls_size+0x30);
    memset(p,0,s->tls_size+0x30);
    if (s->tls_file) memcpy(p+0x30,ppu_at(c,s->tls_address,s->tls_file),s->tls_file);
    ppu_dirty(c,block,s->tls_size+0x30);
    return block;
}
static PpuStatus lwmutex_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3];
    if (!pointer(c,a,24,4)) return PPU_BAD_ADDRESS;
    if (g[11]==H_SYS_LWMUTEX_CREATE) {
        if (!pointer(c,g[4],16,4)) return PPU_BAD_ADDRESS;
        uint32_t protocol=get32(c,g[4]),recursive=get32(c,g[4]+4);
        if ((recursive!=16 && recursive!=32) || (protocol!=1 && protocol!=2 && protocol!=4)) return reply(c,E_INVAL);
        SyncObject *o=new_object(s,MUTEX);
        if (!o) return reply(c,E_AGAIN);
        o->recursive=recursive==16;
        o->guest=(uint32_t)a;
        o->light=1;
        ppu_write32(c,a+4,0);
        ppu_write32(c,a+8,recursive|protocol);
        ppu_write32(c,a+16,o->id);
        ppu_write32(c,a+20,0);
        mirror(s,o);
        return reply(c,0);
    }
    SyncObject *o=find_object(s,get32(c,a+16),MUTEX);
    if (!o || !o->light) return reply(c,E_INVAL);
    switch (g[11]) {
    case H_SYS_LWMUTEX_DESTROY:
        if (o->owner || oldest(s,o->id)) return reply(c,E_BUSY);
        o->id=0;
        ppu_write32(c,a,0xfffffffeu);
        return reply(c,0);
    case H_SYS_LWMUTEX_LOCK: return reply(c,lock_mutex(s,o,g[4],1));
    case H_SYS_LWMUTEX_TRYLOCK: return reply(c,lock_mutex(s,o,0,0));
    default: return reply(c,unlock_mutex(s,o));
    }
}
static PpuStatus lwcond_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3];
    if (!pointer(c,a,8,4)) return PPU_BAD_ADDRESS;
    if (g[11]==H_SYS_LWCOND_CREATE) {
        if (!pointer(c,g[4],24,4)) return PPU_BAD_ADDRESS;
        SyncObject *m=find_object(s,get32(c,g[4]+16),MUTEX);
        if (!m) return reply(c,E_SRCH);
        SyncObject *o=new_object(s,CONDITION);
        if (!o) return reply(c,E_AGAIN);
        o->mutex=m->id;
        o->light=1;
        ppu_write32(c,a,(uint32_t)g[4]);
        ppu_write32(c,a+4,o->id);
        return reply(c,0);
    }
    SyncObject *o=find_object(s,get32(c,a+4),CONDITION);
    if (!o || !o->light) return reply(c,E_SRCH);
    switch (g[11]) {
    case H_SYS_LWCOND_DESTROY:
        if (oldest(s,o->id)) return reply(c,E_BUSY);
        o->id=0;
        return reply(c,0);
    case H_SYS_LWCOND_WAIT: return reply(c,wait_condition(s,o,g[4]));
    case H_SYS_LWCOND_SIGNAL: return reply(c,signal_condition(s,o,0,0));
    case H_SYS_LWCOND_SIGNAL_ALL: return reply(c,signal_condition(s,o,1,0));
    default: return reply(c,signal_condition(s,o,0,(uint32_t)g[4]));
    }
}

static PrxModule *find_module(Session *s,uint32_t id) {
    for (unsigned i=0;i<MODULES;i++)
        if (s->link.modules[i].state!=MODULE_FREE && s->link.modules[i].id==id) return s->link.modules+i;
    return NULL;
}
static uint32_t load_module(Ppu *c,Session *s,const char *path) {
    uint8_t *file=NULL,*elf=NULL;
    size_t n=0;
    if (!vfs_load(&s->fs,path,&file,&n)) return E_NOENT;
    snprintf(s->report->module_path,sizeof s->report->module_path,"%s",path);
    uint32_t rc;
    SelfStatus status=self_detect(file,n)?self_extract(file,n,&elf,&n):SELF_OK;
    if (status!=SELF_OK) {
        s->report->module_error=self_status(status);
        rc=status==SELF_MEMORY?E_NOMEM:PRX_UNSUPPORTED;
    } else {
        PrxModule *m;
        uint64_t before=s->map->committed;
        const char *error=loader_prx(c,&s->link,elf?elf:file,n,path,USER_LOW,USER_HIGH,&m);
        s->user_used+=(uint32_t)(s->map->committed-before);
        s->report->module_error=error;
        if (!error) ++s->report->modules;
        rc=error?PRX_UNSUPPORTED:m->id;
    }
    free(elf);
    free(file);
    return rc;
}
static PpuStatus module_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    switch (g[11]) {
    case H_SYS_PRX_LOAD_MODULE: {
        const char *path=guest_string(c,g[3]);
        return path?reply(c,load_module(c,s,path)):PPU_BAD_ADDRESS;
    }
    case H_SYS_PRX_GET_MODULE_ID_BY_NAME: {
        const char *name=guest_string(c,g[3]);
        if (!name) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<MODULES;i++)
            if (s->link.modules[i].state!=MODULE_FREE && !strcmp(s->link.modules[i].name,name)) return reply(c,s->link.modules[i].id);
        return reply(c,PRX_UNKNOWN);
    }
    case H_SYS_PRX_GET_MODULE_ID_BY_ADDRESS: case H_SYS_PRX_GET_MY_MODULE_ID: {
        uint32_t at=(uint32_t)(g[11]==H_SYS_PRX_GET_MY_MODULE_ID?c->lr:g[3]);
        for (unsigned i=0;i<MODULES;i++) {
            const PrxModule *m=s->link.modules+i;
            for (unsigned k=0;m->state!=MODULE_FREE && k<m->segments;k++)
                if (m->segment[k] && at>=m->segment[k] && at-m->segment[k]<m->size[k]) return reply(c,m->id);
        }
        return reply(c,PRX_UNKNOWN);
    }
    }
    PrxModule *m=find_module(s,(uint32_t)g[3]);
    if (!m) return reply(c,PRX_UNKNOWN);
    if (g[11]==H_SYS_PRX_UNLOAD_MODULE) {
        if (m->state==MODULE_STARTED) return reply(c,PRX_NOT_REMOVABLE);
        uint64_t before=s->map->committed;
        loader_unload(c,&s->link,m);
        s->user_used-=(uint32_t)(before-s->map->committed);
        return reply(c,0);
    }
    int start=g[11]==H_SYS_PRX_START_MODULE;
    uint32_t args=(uint32_t)g[4],argp=(uint32_t)g[5],result=(uint32_t)g[6];
    if (!result) return reply(c,E_INVAL);
    if (!pointer(c,result,4,4)) return PPU_BAD_ADDRESS;
    if (start && m->state==MODULE_STARTED) return reply(c,PRX_ALREADY_STARTED);
    if (!start && m->state!=MODULE_STARTED) return reply(c,m->state==MODULE_STOPPED?PRX_ALREADY_STOPPED:PRX_NOT_STARTED);
    m->state=start?MODULE_STARTED:MODULE_STOPPED;
    uint32_t entry=start?m->start:m->stop;
    if (!entry) { ppu_write32(c,result,0); return reply(c,0); }
    g[3]=args;
    g[4]=argp;
    return guest_call(c,s,entry,CB_MODULE,result,m->id);
}

// cellSysmodule identifiers. PS3NX2 provides the ones marked host itself. The others are real PRX files, and
// the user's own decrypted copy under dev_flash may also replace a host one. Nothing pretends to be loaded.
static const struct { uint16_t id; uint8_t host; const char *file; } system_modules[]={
    {0x0e,1,NULL},{0x10,1,NULL},{0x11,1,NULL},{0x14,1,NULL},{0x15,1,NULL},{0x17,1,NULL},{0x32,1,NULL},{0x33,1,NULL},{0x3e,1,NULL},{0x31,1,NULL},
    {0x09,1,"librtc"},{0x0a,1,"libsre"},{0x0d,1,"libsync"},{0x0f,1,"libjpgdec"},{0x18,1,"libpngdec"},{0x1e,1,"libl10n"},
    {0x00,1,"libnet"},{0x01,0,"libhttp"},{0x03,0,"libssl"},{0x05,1,"libvdec"},{0x06,1,"libadec"},{0x24,1,NULL},{0x25,1,NULL},{0x26,1,NULL},{0x27,1,NULL},{0x28,1,NULL},{0x29,1,NULL},{0x2b,1,NULL},{0x2c,1,NULL},{0xf01c,1,NULL},{0xf01d,1,NULL},{0xf01e,1,NULL},{0x07,0,"libdmux"},{0x08,0,"libvpost"},{0x0b,0,"libovis"},{0x0c,0,"libsheap"},
    {0x12,0,"libpamf"},{0x13,0,"libatrac3plus"},{0x16,0,"libsysutil_np"},{0x19,0,"libfont"},{0x1a,0,"libfontFT"},{0x1b,0,"libfreetype"},{0x1c,0,"libusbd"},{0x1d,0,"libsail"},{0x1f,0,"libresc"},
    {0x20,0,"libdaisy"},{0x21,0,"libkey2char"},{0x22,0,"libmic"},{0x23,1,"libcamera"},{0x3d,0,"libjpgenc"},{0x43,0,"libfiber"},{0x46,0,"libvoice"},{0x50,0,"libspurs_jq"},{0x52,0,"libpngenc"},
    {0x55,0,"libsync2"},{0x57,0,"librudp"},{0x5a,1,"libgem"}};
_Static_assert(sizeof system_modules/sizeof *system_modules<=SYSTEM_MODULES,"room for the state of every module");
static void module_note(GuestReport *r,const char *name,const char *from) {
    size_t n=strlen(r->system_modules);
    snprintf(r->system_modules+n,sizeof r->system_modules-n,"%s%s=%s",n?" ":"",name,from);
}
// Decoder modules exist only in builds with decoders.
static int decoder_missing(unsigned id) { return (id==0x05 || id==0x24 || id==0x25 || id==0x2b || (id>=0x27 && id<=0x29) || (id>=0xf01c && id<=0xf01e)) && !codec_available(CODEC_H264); }
static PpuStatus sysmodule_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    if (g[11]==H_CELLSYSMODULEINITIALIZE || g[11]==H_CELLSYSMODULEFINALIZE) return reply(c,0);
    for (unsigned i=0;i<sizeof system_modules/sizeof *system_modules;i++) {
        if (system_modules[i].id!=(uint16_t)g[3]) continue;
        uint32_t *loaded=s->system_module+i;
        switch (g[11]) {
        case H_CELLSYSMODULEISLOADED: return reply(c,*loaded?0:SYSMODULE_UNLOADED);
        case H_CELLSYSMODULEUNLOADMODULE:
            if (!*loaded) return reply(c,SYSMODULE_UNLOADED);
            *loaded=0;
            return reply(c,0);
        }
        if (*loaded) return reply(c,SYSMODULE_DUPLICATED);
        char path[96],name[12];
        snprintf(name,sizeof name,"0x%02x",system_modules[i].id);
        const char *label=system_modules[i].file?system_modules[i].file:name;
        if (decoder_missing(system_modules[i].id)) { module_note(s->report,label,"missing"); if (!s->report->module_error) s->report->module_error="this build has no decoders"; return reply(c,SYSMODULE_FATAL); }
        if (!system_modules[i].file || (system_modules[i].host && !(s->io && s->io->firmware))) { *loaded=1; module_note(s->report,label,"host"); return reply(c,0); }
        snprintf(path,sizeof path,"/dev_flash/sys/external/%s.sprx",system_modules[i].file);
        uint32_t id=load_module(c,s,path);
        if (id>>31 && system_modules[i].host) { *loaded=1; module_note(s->report,label,"host"); s->report->module_error=NULL; return reply(c,0); }
        module_note(s->report,label,id>>31?"missing":"firmware");
        if (id>>31) {
            // Name the library a title needs instead of pretending it loaded.
            snprintf(s->report->module_path,sizeof s->report->module_path,"%s",path);
            if (!s->report->module_error) s->report->module_error="not installed";
            return reply(c,SYSMODULE_FATAL);
        }
        *loaded=id;
        PrxModule *m=find_module(s,id);
        m->state=MODULE_STARTED;
        if (!m->start) return reply(c,0);
        g[3]=g[4]=0;
        return guest_call(c,s,m->start,CB_MODULE,0,id);
    }
    return reply(c,SYSMODULE_UNKNOWN);
}
static const uint16_t modes[][3]={{1,1920,1080},{2,1280,720},{4,720,480},{5,720,576},{10,1600,1080},{11,1440,1080},{12,1280,1080},{13,960,1080}};
static PpuStatus sysutil_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4];
    switch (g[11]) {
    case H_CELLSYSUTILREGISTERCALLBACK:
        if (a>=4) return reply(c,SYSUTIL_VALUE);
        s->sysutil[a]=(uint32_t)b; s->sysutil_data[a]=(uint32_t)g[5];
        return reply(c,0);
    case H_CELLSYSUTILUNREGISTERCALLBACK:
        if (a>=4) return reply(c,SYSUTIL_VALUE);
        s->sysutil[a]=0;
        return reply(c,0);
    case H_CELLSYSUTILCHECKCALLBACK: return reply(c,0); // no system events are pending
    case H_CELLSYSUTILGETSYSTEMPARAMINT: {
        static const int32_t values[][2]={{0x111,1},{0x112,1},{0x114,1},{0x115,1},{0x116,60},{0x117,0},{0x121,0},{0x123,0},{0x141,0},{0x151,0},{0x152,1},{0x156,0},{0x157,0}};
        if (!b) return reply(c,SYSUTIL_VALUE);
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<sizeof values/sizeof *values;i++) if ((int32_t)a==values[i][0]) {
            ppu_write32(c,b,(uint32_t)values[i][1]);
            return reply(c,0);
        }
        return reply(c,SYSUTIL_VALUE);
    }
    case H_CELLVIDEOOUTGETSTATE: {
        if (!g[5]) return reply(c,VIDEO_ILLEGAL);
        if (a>1) return reply(c,VIDEO_NO_OUTPUT);
        if (a==1 || b) return reply(c,VIDEO_NO_DEVICE);
        // Enabled, RGB, 720p progressive, 16:9, 59.94 Hz
        const uint8_t state[16]={0,1,0,0,0,0,0,0,s->video_mode,1,0,2,0,0,0,1};
        return guest_store(c,g[5],state,16)?reply(c,0):PPU_BAD_ADDRESS;
    }
    case H_CELLVIDEOOUTGETRESOLUTION:
        if (!b) return reply(c,VIDEO_ILLEGAL);
        if (!pointer(c,b,4,2)) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<8;i++) if (modes[i][0]==(uint32_t)a) {
            const uint8_t size[4]={(uint8_t)(modes[i][1]>>8),(uint8_t)modes[i][1],(uint8_t)(modes[i][2]>>8),(uint8_t)modes[i][2]};
            guest_store(c,b,size,4);
            return reply(c,0);
        }
        return reply(c,VIDEO_ILLEGAL);
    case H_CELLVIDEOOUTCONFIGURE: {
        const uint8_t *p=b?ppu_at(c,b,16):NULL;
        if (!b) return reply(c,VIDEO_ILLEGAL);
        if (!p) return PPU_BAD_ADDRESS;
        if (a) return reply(c,VIDEO_NO_OUTPUT);
        if (!get32(c,b+12)) return reply(c,VIDEO_RANGE);
        for (unsigned i=0;i<4;i++) if (modes[i][0]==p[0]) { s->video_mode=p[0]; return reply(c,0); }
        return reply(c,VIDEO_NO_MODE);
    }
    case H_CELLVIDEOOUTGETRESOLUTIONAVAILABILITY:
        if (a>1) return reply(c,VIDEO_NO_OUTPUT);
        return reply(c,!a && (b==1 || b==2 || b==4) && (g[5]==0 || g[5]==2));
    default: return PPU_UNSUPPORTED;
    }
}

static PpuStatus callback_return(Ppu *c,Session *s) {
    GuestThread *t=&s->threads[s->current];
    if (!t->depth) return PPU_BAD_ADDRESS;
    Callback f=t->frames[--t->depth];
    uint32_t value=(uint32_t)c->gpr[3];
    c->lr=f.lr;
    c->gpr[1]=f.sp;
    c->gpr[2]=f.toc;
    c->pc=(uint32_t)f.lr&~3u;
    if (f.kind==CB_SAVE) return save_returned(c,s);
    if (f.kind==CB_TROPHY) return trophy_registered(c,s,f.arg,f.extra);
    if (f.kind==CB_ONCE) {
        ppu_write32(c,f.arg,1);
        GuestThread *w;
        while ((w=oldest(s,f.arg))) wake(w);
    } else if (f.arg) ppu_write32(c,f.arg,value);
    return reply(c,0);
}
static PpuStatus runtime_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4];
    unsigned id=(unsigned)g[11];
    GuestThread *self=&s->threads[s->current];
    expire_waits(s);
    if (id>=H_SYS_LWMUTEX_CREATE && id<=H_SYS_LWMUTEX_UNLOCK) return lwmutex_call(c,s);
    if (id>=H_SYS_LWCOND_CREATE && id<=H_SYS_LWCOND_SIGNAL_TO) return lwcond_call(c,s);
    if (id>=H_SYS_STRLEN && id<=H_SYS_TOUPPER) return string_call(c);
    if (id>=H_SYS_PRINTF && id<=H_SYS_VSNPRINTF) return print_call(c,s);
    if (id>=H_SYS_PRX_LOAD_MODULE && id<=H_SYS_PRX_GET_MY_MODULE_ID) return module_call(c,s);
    if (id>=H_SYS_MMAPPER_ALLOCATE_MEMORY && id<=H_SYS_MMAPPER_UNMAP_MEMORY) return memory_call(c,s);
    if (id>=H_CELLSYSMODULEINITIALIZE && id<=H_CELLSYSMODULEISLOADED) return sysmodule_call(c,s);
    if (id>=H_CELLSYSUTILREGISTERCALLBACK && id<=H_CELLVIDEOOUTGETRESOLUTIONAVAILABILITY) return sysutil_call(c,s);
    switch (id) {
    case H_CALLBACK_RETURN: return callback_return(c,s);
    case H_THREAD_RETURN: case H_SYS_PPU_THREAD_EXIT: return exit_thread(s,self,a);
    case H_SYS_INITIALIZE_TLS:
        if (g[13]) return PPU_OK;
        if ((uint32_t)g[5]>(uint32_t)g[6] || (uint32_t)g[6]>ARENA/2 || (g[5] && !pointer(c,b,g[5],1))) return PPU_BAD_ADDRESS;
        s->tls_address=(uint32_t)b;
        s->tls_file=(uint32_t)g[5];
        s->tls_size=(uint32_t)g[6];
        self->tls=new_tls(s);
        if (!self->tls) return PPU_BAD_ADDRESS;
        g[13]=self->tls+0x7030;
        return PPU_OK;
    case H_SYS_PROCESS_IS_STACK: return reply(c,(uint32_t)a>>28==0xd);
    case H_SYS_TIME_GET_SYSTEM_TIME: g[3]=guest_now(s); return PPU_OK;
    case H_SYS_PPU_THREAD_GET_ID:
        if (!pointer(c,a,8,8)) return PPU_BAD_ADDRESS;
        put64(c,(uint32_t)a,self->id);
        return reply(c,0);
    case H_SYS_PPU_THREAD_CREATE: { // id, entry, argument, priority, stack, flags, name
        if (!pointer(c,a,8,8) || !pointer(c,b,8,4)) return PPU_BAD_ADDRESS;
        if (g[8]>1) return PPU_UNSUPPORTED; // interrupt threads
        uint32_t tls=new_tls(s);
        if (!tls) return reply(c,E_NOMEM);
        GuestThread *t;
        uint32_t rc=create_thread(c,s,(uint32_t)b,tls+0x7030,g[5],0,(int32_t)g[6],g[7]&UINT32_MAX,g[8],&t);
        if (rc) { heap_free(s,tls); return reply(c,rc); }
        t->tls=tls;
        t->state=READY;
        put64(c,(uint32_t)a,t->id);
        return reply(c,0);
    }
    case H_SYS_PPU_THREAD_ONCE: {
        if (!pointer(c,a,4,4)) return PPU_BAD_ADDRESS;
        if (get32(c,a)) return reply(c,0);
        for (unsigned i=0;i<THREADS;i++) for (unsigned k=0;k<s->threads[i].depth;k++)
            if (s->threads[i].state!=UNUSED && s->threads[i].frames[k].kind==CB_ONCE && s->threads[i].frames[k].arg==(uint32_t)a) {
                park(s,self,(uint32_t)a,0); // another thread is running the initializer
                return reply(c,0);
            }
        return guest_call(c,s,(uint32_t)b,CB_ONCE,(uint32_t)a,0);
    }
    case H_SYS_SPINLOCK_INITIALIZE: case H_SYS_SPINLOCK_UNLOCK:
        return ppu_write32(c,a,0);
    case H_SYS_SPINLOCK_LOCK: case H_SYS_SPINLOCK_TRYLOCK:
        if (!pointer(c,a,4,4)) return PPU_BAD_ADDRESS;
        if (!get32(c,a)) { ppu_write32(c,a,0xabadcafe); return reply(c,0); }
        if (id==H_SYS_SPINLOCK_TRYLOCK) return reply(c,E_BUSY);
        c->pc-=4; // repeat the call after the owner had a turn
        s->yielded=1;
        return PPU_OK;
    case H_SYS_HEAP_CREATE_HEAP: g[3]=++s->serial; return PPU_OK;
    case H_SYS_HEAP_DELETE_HEAP: return reply(c,0);
    case H_SYS_MALLOC: g[3]=heap_alloc(s,(uint32_t)a,16); return PPU_OK;
    case H_SYS_HEAP_MALLOC: g[3]=heap_alloc(s,(uint32_t)b,16); return PPU_OK;
    case H_SYS_MEMALIGN: g[3]=heap_alloc(s,(uint32_t)b,(uint32_t)a); return PPU_OK;
    case H_SYS_HEAP_MEMALIGN: g[3]=heap_alloc(s,(uint32_t)g[5],(uint32_t)b); return PPU_OK;
    case H_SYS_FREE: case H_SYS_HEAP_FREE: {
        uint32_t at=(uint32_t)(id==H_SYS_FREE?a:b);
        return reply(c,!at || heap_free(s,at)?0:E_INVAL);
    }
    case H_SYS_SPU_IMAGE_IMPORT: case H_SYS_SPU_IMAGE_CLOSE: case H_SYS_RAW_SPU_LOAD: case H_SYS_RAW_SPU_IMAGE_LOAD: return spu_library(c,s);
    case H_CONSOLE_PUTC: { char ch=(char)a; tty_text(s,&ch,1); return PPU_OK; }
    case H_CONSOLE_WRITE: {
        const uint8_t *p=ppu_at(c,a,(uint32_t)b);
        if (b && !p) return PPU_BAD_ADDRESS;
        tty_text(s,(const char*)p,(uint32_t)b);
        return PPU_OK;
    }
    default: return PPU_UNSUPPORTED;
    }
}
