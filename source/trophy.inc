// SPDX-License-Identifier: GPL-2.0-only
// sceNpTrophy and the part of sceNp that a console without a network account answers. Structures, checks and error codes
// follow RPCS3's sceNpTrophy.cpp and sceNp.cpp.
enum { TROPHY_ALREADY=0x80022901u, TROPHY_NOT_READY, TROPHY_NOT_SUPPORTED, TROPHY_NOT_REGISTERED, TROPHY_ARGUMENT=0x80022906u, TROPHY_MOST, TROPHY_NO_CONTEXT=0x8002290au,
    TROPHY_READ_ONLY=0x8002290eu, TROPHY_STOPPED, TROPHY_ABORTED, TROPHY_NO_HANDLE, TROPHY_LOCKED, TROPHY_HIDDEN, TROPHY_IS_PLATINUM, TROPHY_TWICE, TROPHY_COMM_ID=0x80022918u,
    TROPHY_NO_PACK=0x8002291bu, TROPHY_BAD_ID=0x80022920u, TROPHY_NO_FILE=0x80022923u, TROPHY_BAD_PACK=0x8002292au };
#define SYSTEM_LANGUAGE 1 // as cellSysutilGetSystemParamInt answers: English
#define TROPHY_HOME "/dev_hdd0/home/00000001/trophy"
static FILE *trophy_open(Session *s,const char *set,const char *name,const char *mode) {
    char path[160];
    snprintf(path,sizeof path,TROPHY_HOME "/%s/%s",set,name);
    return vfs_host_open(&s->fs,path,mode);
}
static int trophy_write(Session *s,const char *set,const char *name,const void *data,size_t size) {
    FILE *f=trophy_open(s,set,name,"wb");
    if (!f) return 0;
    int ok=fwrite(data,1,size,f)==size;
    return !fclose(f) && ok;
}
static int trophy_pack(Session *s,const char *set,uint8_t **data,size_t *size) {
    char path[160],id[16]="";
    snprintf(path,sizeof path,"/dev_bdvd/PS3_GAME/TROPDIR/%s/TROPHY.TRP",set);
    if (vfs_load(&s->fs,path,data,size)) return 1;
    // Programs started from a single file have no title: they keep their pack under HOMEBREW.
    if (!game_parameter(s,"TITLE_ID",id,sizeof id,NULL)) strcpy(id,"HOMEBREW");
    if (!plain_name(id)) return 0;
    snprintf(path,sizeof path,"/dev_hdd0/game/%s/TROPDIR/%s/TROPHY.TRP",id,set);
    return vfs_load(&s->fs,path,data,size);
}
static int trophy_read(Session *s,TrophyContext *t) { // an installed set
    char path[160]; uint8_t *d=NULL; size_t n;
    TrophySet *set=calloc(1,sizeof *set);
    snprintf(path,sizeof path,TROPHY_HOME "/%s/TROPCONF.SFM",t->name);
    int ok=set && vfs_load(&s->fs,path,&d,&n) && trophy_parse(set,(const char*)d,n);
    free(d); d=NULL;
    snprintf(path,sizeof path,TROPHY_HOME "/%s/UNLOCKED.DAT",t->name);
    if (ok && vfs_load(&s->fs,path,&d,&n)) trophy_load(set,d,n);
    free(d);
    if (!ok) { free(set); return 0; }
    free(t->set); t->set=set;
    return 1;
}
static uint32_t trophy_install(Session *s,TrophyContext *t) {
    uint8_t *d; size_t size; char folder[96];
    if (!trophy_pack(s,t->name,&d,&size)) return TROPHY_NO_PACK;
    static TrophyFile file[512]; // the caller holds the guest lock
    int n=trophy_files(d,size,file,512),conf=-1,plain=-1;
    snprintf(folder,sizeof folder,TROPHY_HOME "/%s",t->name);
    int ok=n>0 && vfs_host_folder(&s->fs,folder);
    char local[16];
    snprintf(local,sizeof local,"TROP_%02u.SFM",(unsigned)SYSTEM_LANGUAGE);
    for (int i=0;i<n;i++) { if (!strcmp(file[i].name,"TROP.SFM") && conf<0) conf=i; else if (!strcmp(file[i].name,local)) conf=i; else if (!strcmp(file[i].name,"TROPCONF.SFM")) plain=i; }
    if (conf<0) conf=plain;
    ok=ok && conf>=0;
    for (int i=0;ok && i<n;i++) {
        size_t k=strlen(file[i].name);
        if (k>4 && !strcmp(file[i].name+k-4,".SFM") && i!=conf) continue;
        ok=plain_name(file[i].name) && file[i].name[0]!='.' && strcmp(file[i].name,"UNLOCKED.DAT") && trophy_write(s,t->name,i==conf?"TROPCONF.SFM":file[i].name,d+file[i].offset,file[i].size);
    }
    free(d);
    return ok && trophy_read(s,t)?0:TROPHY_BAD_PACK;
}
static uint32_t trophy_context(Session *s,uint64_t context,uint64_t handle,int writes,TrophyContext **out) {
    if (context<1 || context>TROPHY_CONTEXTS) return TROPHY_ARGUMENT;
    TrophyContext *t=s->trophy+context-1;
    if (!t->name[0]) return TROPHY_NO_CONTEXT;
    if (writes && t->read_only) return TROPHY_READ_ONLY;
    if (handle<1 || handle>TROPHY_CONTEXTS) return TROPHY_ARGUMENT;
    if (!s->trophy_handle[handle-1]) return TROPHY_NO_HANDLE;
    if (s->trophy_handle[handle-1]==2) return TROPHY_ABORTED;
    *out=t;
    return 0;
}
static void trophy_event(Session *s,const TrophyContext *t,uint32_t context,uint32_t status,uint32_t done,uint32_t of) {
    if (s->posted_count<POSTED) s->posted[s->posted_count++]=(Posted){t->callback,{context,status,done,of,t->user}};
}
static PpuStatus trophy_registered(Ppu *c,Session *s,uint32_t context,uint32_t handle) { // the title answered to "may this be installed"
    TrophyContext *t;
    if ((int32_t)c->gpr[3]<0) return reply(c,TROPHY_STOPPED);
    if (!s->trophies) return reply(c,TROPHY_NOT_READY);
    uint32_t rc=trophy_context(s,context,handle,0,&t);
    if (rc || (rc=trophy_install(s,t))) return reply(c,rc);
    uint32_t last=t->set->count?t->set->count-1:0,tail=(last>9?last:9)-5;
    for (uint32_t i=0;i<=3;i++) trophy_event(s,t,context,5,i,3);
    for (uint32_t i=0;i<=last;i++) trophy_event(s,t,context,6,i,last);
    for (uint32_t i=0;i<=tail;i++) trophy_event(s,t,context,7,i,tail);
    trophy_event(s,t,context,8,0,0);
    return reply(c,0);
}
static void trophy_reset(Session *s) {
    for (unsigned i=0;i<TROPHY_CONTEXTS;i++) free(s->trophy[i].set);
    memset(s->trophy,0,sizeof s->trophy); memset(s->trophy_handle,0,sizeof s->trophy_handle);
    s->trophies=0;
}
static PpuStatus trophy_icon(Ppu *c,Session *s,const char *set,const char *name,uint64_t buffer,uint64_t size) {
    FILE *f=trophy_open(s,set,name,"rb");
    if (!f) return reply(c,TROPHY_NO_FILE);
    long n=fseek(f,0,SEEK_END)?-1:ftell(f);
    int ok=n>=0 && !fseek(f,0,SEEK_SET);
    if (ok && buffer && get32(c,size)>=(uint32_t)n) {
        uint8_t *p=ppu_at(c,buffer,(uint32_t)n);
        if (n && !p) { fclose(f); return PPU_BAD_ADDRESS; }
        ok=fread(p,1,(size_t)n,f)==(size_t)n;
        ppu_dirty(c,buffer,(uint32_t)n);
    }
    fclose(f);
    if (!ok) return reply(c,TROPHY_NO_FILE);
    ppu_write32(c,size,(uint32_t)n);
    return reply(c,0);
}
static PpuStatus trophy_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11];
    TrophyContext *t=NULL;
    uint32_t rc;
    switch (id) {
    case H_SCENPTROPHYINIT:
        if (s->trophies) return reply(c,TROPHY_ALREADY);
        if (g[6]) return reply(c,TROPHY_NOT_SUPPORTED);
        s->trophies=1; return reply(c,0);
    case H_SCENPTROPHYTERM: if (!s->trophies) return reply(c,TROPHY_NOT_READY); trophy_reset(s); return reply(c,0);
    case H_SCENPTROPHYDESTROYHANDLE: case H_SCENPTROPHYABORTHANDLE:
        if (g[3]<1 || g[3]>TROPHY_CONTEXTS) return reply(c,TROPHY_ARGUMENT);
        if (!s->trophy_handle[g[3]-1]) return reply(c,TROPHY_NO_HANDLE);
        s->trophy_handle[g[3]-1]=id==H_SCENPTROPHYABORTHANDLE?2:0; return reply(c,0);
    }
    if (!s->trophies) return reply(c,TROPHY_NOT_READY);
    switch (id) {
    case H_SCENPTROPHYCREATEHANDLE:
        if (!g[3]) return reply(c,TROPHY_ARGUMENT);
        if (!pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<TROPHY_CONTEXTS;i++) if (!s->trophy_handle[i]) { s->trophy_handle[i]=1; ppu_write32(c,g[3],i+1); return reply(c,0); }
        return reply(c,TROPHY_MOST);
    case H_SCENPTROPHYCREATECONTEXT: { // context, communication id, its signature, options
        if (!g[3] || !g[4] || !g[5]) return reply(c,TROPHY_ARGUMENT);
        if (g[6]>1) return reply(c,TROPHY_NOT_SUPPORTED);
        const uint8_t *who=ppu_at(c,g[4],12),*sign=ppu_at(c,g[5],160);
        if (!who || !sign || !pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS;
        static const uint8_t head[12]={0xb9,0xdd,0xe1,0x3b,1};
        if (who[10]>99 || memcmp(sign,head,12)) return reply(c,TROPHY_COMM_ID);
        char name[16]={0};
        memcpy(name,who,9);
        if (!plain_name(name) || strchr(name,'.')) return reply(c,TROPHY_COMM_ID);
        size_t n=strlen(name);
        snprintf(name+n,sizeof name-n,"_%02u",who[10]);
        for (unsigned i=0;i<TROPHY_CONTEXTS;i++) if (!s->trophy[i].name[0]) {
            memcpy(s->trophy[i].name,name,sizeof name); s->trophy[i].read_only=(int)g[6];
            ppu_write32(c,g[3],i+1); return reply(c,0);
        }
        return reply(c,TROPHY_MOST);
    }
    case H_SCENPTROPHYDESTROYCONTEXT:
        if (g[3]<1 || g[3]>TROPHY_CONTEXTS) return reply(c,TROPHY_ARGUMENT);
        t=s->trophy+g[3]-1;
        if (!t->name[0]) return reply(c,TROPHY_NO_CONTEXT);
        free(t->set); memset(t,0,sizeof *t); return reply(c,0);
    }
    if ((id==H_SCENPTROPHYGETREQUIREDDISKSPACE || id==H_SCENPTROPHYGETGAMEPROGRESS) && !g[5]) return reply(c,TROPHY_ARGUMENT);
    if ((id==H_SCENPTROPHYGETREQUIREDDISKSPACE || id==H_SCENPTROPHYSETSOUNDLEVEL) && g[6]) return reply(c,TROPHY_NOT_SUPPORTED);
    if (id==H_SCENPTROPHYSETSOUNDLEVEL && ((uint32_t)g[5]<20 || (uint32_t)g[5]>100)) return reply(c,TROPHY_ARGUMENT);
    if (id==H_SCENPTROPHYGETTROPHYUNLOCKSTATE && (!g[5] || !g[6])) return reply(c,TROPHY_ARGUMENT);
    if (id==H_SCENPTROPHYGETTROPHYINFO && (uint32_t)g[5]>=TROPHIES) return reply(c,TROPHY_BAD_ID);
    if ((rc=trophy_context(s,g[3],g[4],id==H_SCENPTROPHYREGISTERCONTEXT || id==H_SCENPTROPHYUNLOCKTROPHY,&t))) return reply(c,rc);
    TrophySet *set=t->set;
    char name[24]; VfsItem item; int64_t times[3]; char folder[96];
    snprintf(folder,sizeof folder,TROPHY_HOME "/%s",t->name);
    switch (id) {
    case H_SCENPTROPHYREGISTERCONTEXT: { // context, handle, callback, user data, options
        if (!g[5]) return reply(c,TROPHY_ARGUMENT);
        if (g[7]>1) return reply(c,TROPHY_NOT_SUPPORTED);
        uint8_t *d; size_t n; PpuStatus call;
        if (!trophy_pack(s,t->name,&d,&n)) return reply(c,TROPHY_NO_PACK);
        free(d);
        t->callback=(uint32_t)g[5]; t->user=(uint32_t)g[6];
        uint32_t context=(uint32_t)g[3],status=vfs_host_list(&s->fs,folder,&item,1,times)<0?1:3; // not installed, installed
        if ((call=guest_call(c,s,t->callback,CB_TROPHY,context,(uint32_t)g[4]))) return call;
        g[3]=context; g[4]=status; g[5]=g[6]=0; g[7]=t->user;
        return PPU_OK;
    }
    case H_SCENPTROPHYGETREQUIREDDISKSPACE: {
        uint8_t *d; size_t n; uint64_t need=0; static TrophyFile file[512];
        if (!pointer(c,g[5],8,8)) return PPU_BAD_ADDRESS;
        if (vfs_host_list(&s->fs,folder,&item,1,times)<0) {
            if (!trophy_pack(s,t->name,&d,&n)) return reply(c,TROPHY_NO_PACK);
            int k=trophy_files(d,n,file,512);
            for (int i=0;i<k;i++) need+=file[i].size;
            free(d);
        }
        put64(c,(uint32_t)g[5],need); return reply(c,0);
    }
    case H_SCENPTROPHYSETSOUNDLEVEL: return reply(c,0);
    case H_SCENPTROPHYGETGAMEICON:
        if (!g[6]) return reply(c,TROPHY_ARGUMENT);
        if (!pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        snprintf(name,sizeof name,"ICON0_%02u.PNG",(unsigned)SYSTEM_LANGUAGE);
        { FILE *f=trophy_open(s,t->name,name,"rb"); if (f) fclose(f); else strcpy(name,"ICON0.PNG"); }
        return trophy_icon(c,s,t->name,name,g[5],g[6]);
    case H_SCENPTROPHYGETTROPHYUNLOCKSTATE: {
        if (!pointer(c,g[5],16,4) || !pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        if (t->read_only) { trophy_read(s,t); set=t->set; }
        else if (!set) return reply(c,TROPHY_NOT_REGISTERED);
        uint32_t bits[4]={0};
        for (unsigned i=0;set && i<set->count;i++) if (set->unlocked[i]) bits[i/32]|=1u<<(i%32);
        for (unsigned i=0;i<4;i++) ppu_write32(c,g[5]+4*i,bits[i]);
        ppu_write32(c,g[6],set?set->count:0); return reply(c,0);
    }
    }
    if (id==H_SCENPTROPHYGETTROPHYICON && !g[7]) return reply(c,TROPHY_ARGUMENT);
    if (id==H_SCENPTROPHYGETTROPHYINFO && !g[6] && !g[7]) return reply(c,TROPHY_ARGUMENT);
    if (!set) return reply(c,TROPHY_NOT_REGISTERED);
    uint32_t which=(uint32_t)g[5];
    switch (id) {
    case H_SCENPTROPHYGETGAMEPROGRESS: {
        unsigned done=0;
        if (!pointer(c,g[5],4,4)) return PPU_BAD_ADDRESS;
        for (unsigned i=0;i<set->count;i++) done+=set->unlocked[i]!=0;
        ppu_write32(c,g[5],set->count?(done*100+set->count/2)/set->count:0); return reply(c,0);
    }
    case H_SCENPTROPHYGETGAMEINFO: { // numbers of all, platinum, gold, silver and bronze, texts | the same numbers unlocked
        if (!g[5] && !g[6]) return reply(c,TROPHY_ARGUMENT);
        if ((g[5] && !pointer(c,g[5],1176,4)) || (g[6] && !pointer(c,g[6],20,4))) return PPU_BAD_ADDRESS;
        uint32_t all[5]={0},got[5]={0};
        for (unsigned i=0;i<set->count;i++) { int k=set->item[i].grade; ++all[0]; if (k) ++all[k]; if (set->unlocked[i]) { ++got[0]; if (k) ++got[k]; } }
        for (unsigned i=0;i<5;i++) { if (g[5]) ppu_write32(c,g[5]+4*i,all[i]); if (g[6]) ppu_write32(c,g[6]+4*i,got[i]); }
        if (g[5]) { put_text(c,(uint32_t)g[5]+20,set->title,128); put_text(c,(uint32_t)g[5]+148,set->detail,1024); ppu_write32(c,g[5]+1172,0); }
        return reply(c,0);
    }
    case H_SCENPTROPHYGETTROPHYINFO: {
        if ((g[6] && !pointer(c,g[6],1164,4)) || (g[7] && !pointer(c,g[7],16,8))) return PPU_BAD_ADDRESS;
        if (which>=set->count) return reply(c,TROPHY_BAD_ID);
        const Trophy *q=set->item+which; int got=set->unlocked[which]!=0;
        if (q->hidden && !got) return reply(c,TROPHY_HIDDEN);
        if (g[6]) {
            uint32_t p=(uint32_t)g[6];
            ppu_write32(c,p,which); ppu_write32(c,p+4,(uint32_t)q->grade);
            put_text(c,p+8,q->name,128); put_text(c,p+136,q->detail,1024); ppu_write32(c,p+1160,(uint32_t)q->hidden<<24);
        }
        if (g[7]) { put64(c,(uint32_t)g[7],set->unlocked[which]); ppu_write32(c,g[7]+8,which); ppu_write32(c,g[7]+12,(uint32_t)got<<24); }
        return reply(c,0);
    }
    case H_SCENPTROPHYGETTROPHYICON:
        if (!pointer(c,g[7],4,4)) return PPU_BAD_ADDRESS;
        if (which>=set->count) return reply(c,TROPHY_BAD_ID);
        if (!set->unlocked[which]) return reply(c,set->item[which].hidden?TROPHY_HIDDEN:TROPHY_LOCKED);
        snprintf(name,sizeof name,"TROP%03u.PNG",(unsigned)which);
        return trophy_icon(c,s,t->name,name,g[6],g[7]);
    case H_SCENPTROPHYUNLOCKTROPHY: {
        if (g[6] && !pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        if (which>=set->count) return reply(c,TROPHY_BAD_ID);
        if (set->item[which].grade==TROPHY_PLATINUM) return reply(c,TROPHY_IS_PLATINUM);
        if (set->unlocked[which]) return reply(c,TROPHY_TWICE);
        PlatformTime n=platform_wall_time();
        uint64_t now=RTC_EPOCH+n.seconds*1000000+n.nanoseconds/1000;
        set->unlocked[which]=now;
        int all=trophy_platinum(set,which);
        if (all>=0) set->unlocked[all]=now;
        uint8_t record[TROPHY_RECORD];
        trophy_save(set,record);
        if (!trophy_write(s,t->name,"UNLOCKED.DAT",record,sizeof record)) { // nothing the player could keep
            set->unlocked[which]=0; if (all>=0) set->unlocked[all]=0;
            return reply(c,0x80022928u);
        }
        s->report->trophies+=1+(all>=0);
        if (g[6]) ppu_write32(c,g[6],(uint32_t)all);
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
}

// sceNp on a console that is not signed in. Nothing here ever pretends to have an account.
enum { NP_NOT_READY=0x8002aa01u, NP_ALREADY, NP_ARGUMENT, NP_OFFLINE=0x8002aa0cu, NP_SMALL=0x8002aa0fu, NP_BASIC_NOT_READY=0x8002a662u, NP_BASIC_ARGUMENT=0x8002a665u, NP_NO_EVENT=0x8002a66au,
    NP_BASIC_MOST, NP_BASIC_NOT_REGISTERED=0x8002a66du };
static PpuStatus np_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    unsigned id=(unsigned)g[11];
    int two=id==H_SCENP2INIT || id==H_SCENP2TERM;
    switch (id) {
    case H_SCENPINIT: case H_SCENP2INIT:
        if (two?s->np&2:s->np&1) return reply(c,NP_ALREADY);
        if (!(s->np&1)) {
            if (!(uint32_t)g[3] || !g[4]) return reply(c,NP_ARGUMENT);
            if ((uint32_t)g[3]<128*1024) return reply(c,NP_SMALL);
        }
        s->np|=two?3:1; return reply(c,0);
    case H_SCENPTERM: if (!(s->np&1)) return reply(c,NP_NOT_READY); s->np&=~5u; return reply(c,0);
    case H_SCENP2TERM: if (!(s->np&2)) return reply(c,NP_NOT_READY); s->np=0; return reply(c,0);
    }
    if (id>=H_SCENPBASICREGISTERHANDLER) {
        if (!(s->np&1)) return reply(c,NP_BASIC_NOT_READY);
        switch (id) {
        case H_SCENPBASICREGISTERHANDLER: case H_SCENPBASICREGISTERCONTEXTSENSITIVEHANDLER:
            if (s->np&4) return reply(c,NP_BASIC_MOST);
            if (!g[3] || !g[4]) return reply(c,NP_BASIC_ARGUMENT);
            s->np|=4; return reply(c,0); // no message will arrive
        case H_SCENPBASICUNREGISTERHANDLER: if (!(s->np&4)) return reply(c,NP_BASIC_NOT_REGISTERED); s->np&=~4u; return reply(c,0);
        case H_SCENPBASICGETEVENT:
            if (!(s->np&4)) return reply(c,NP_BASIC_NOT_REGISTERED);
            return reply(c,g[3] && g[4] && g[5] && g[6]?NP_NO_EVENT:NP_BASIC_ARGUMENT);
        case H_SCENPBASICGETFRIENDLISTENTRYCOUNT: return reply(c,g[3]?0x8002aa06u:NP_BASIC_ARGUMENT); // needs an account
        }
        return PPU_UNSUPPORTED;
    }
    if (!(s->np&1)) return reply(c,NP_NOT_READY);
    switch (id) {
    case H_SCENPMANAGERUNREGISTERCALLBACK: return reply(c,0);
    case H_SCENPMANAGERREGISTERCALLBACK: return reply(c,g[3]?0:NP_ARGUMENT); // called when the state changes: it never does
    case H_SCENPMANAGERGETSTATUS:
        if (!g[3]) return reply(c,NP_ARGUMENT);
        if (!pointer(c,g[3],4,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,g[3],0xffffffffu); return reply(c,0); // offline
    case H_SCENPMANAGERGETCONTENTRATINGFLAG: return reply(c,g[3] && g[4]?NP_OFFLINE:NP_ARGUMENT);
    default: return reply(c,g[3]?NP_OFFLINE:NP_ARGUMENT); // everything that describes the account
    }
}
