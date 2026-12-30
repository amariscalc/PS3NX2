// SPDX-License-Identifier: GPL-2.0-only
// cellSaveData without a selection screen: AutoSave, AutoLoad, ListAuto and Fixed.
// The title's callbacks run on the calling thread, one after another. Structures and
// error codes follow RPCS3's cellSaveData.h. Files are stored in the clear: the
// console would encrypt secure files with keys this project does not carry.
enum { SAVE_CBRESULT=0x8002b401u, SAVE_ACCESS, SAVE_INTERNAL, SAVE_PARAM, SAVE_NOSPACE, SAVE_BROKEN, SAVE_FAILURE, SAVE_BUSY, SAVE_NODATA=0x8002b40bu };
enum { SAVE_FIXED=1, SAVE_STAT, SAVE_FILE };
enum { SV_RESULT=0, SV_GET=64, SV_SET=2048, SV_BYTES=4096, SFO_BYTES=1552, FILE_ENTRY=56 };
#define SAVE_HOME "/dev_hdd0/home/00000001/savedata"
static void put_text(Ppu *c,uint32_t at,const char *v,unsigned room) { for (unsigned i=0;i<room;i++) { set8(c,at+i,*v && i+1<room?(uint8_t)*v:0); if (*v) ++v; } }
static void take_text(Ppu *c,uint32_t at,char *out,unsigned room) { unsigned i=0; for (;i+1<room && ts8(c,at+i);i++) out[i]=(char)ts8(c,at+i); out[i]=0; }
static int plain_name(const char *n) { // no way out of the save folder
    if (!*n) return 0;
    for (;*n;n++) if (!((*n>='A' && *n<='Z') || (*n>='a' && *n<='z') || (*n>='0' && *n<='9') || *n=='_' || *n=='-' || *n=='.')) return 0;
    return 1;
}
static FILE *save_file(Session *s,const char *dir,const char *name,const char *mode) {
    char path[160];
    if (!plain_name(name) || !strcmp(name,".") || !strcmp(name,"..")) return NULL;
    snprintf(path,sizeof path,SAVE_HOME "/%s/%s",dir,name);
    return vfs_host_open(&s->fs,path,mode);
}
// PARAM.SFO of a save: keys in alphabetical order, all values in the clear.
static int save_sfo(Session *s,Ppu *c,const char *dir,uint32_t param) {
    static const char *const keys[]={"ATTRIBUTE","CATEGORY","DETAIL","PARENTAL_LEVEL","SAVEDATA_DIRECTORY","SAVEDATA_LIST_PARAM","SUB_TITLE","TITLE"};
    static const uint16_t room[]={4,4,1024,4,64,8,128,128};
    uint8_t out[2048]={0};
    char text[1024];
    unsigned names=0,data=0,n=8,table=20+16*n;
    for (unsigned i=0;i<n;i++) names+=(unsigned)strlen(keys[i])+1;
    unsigned values=(table+names+3)&~3u,at=table;
    #define LE32(p,v) do { uint32_t q=(v); (p)[0]=(uint8_t)q; (p)[1]=(uint8_t)(q>>8); (p)[2]=(uint8_t)(q>>16); (p)[3]=(uint8_t)(q>>24); } while (0)
    memcpy(out,"\0PSF\1\1\0\0",8); LE32(out+8,table); LE32(out+12,values); LE32(out+16,n);
    for (unsigned i=0;i<n;i++) {
        uint8_t *e=out+20+16*i,*v=out+values+data;
        int number=i==0 || i==3;
        unsigned length=4;
        if (number) LE32(v,param?get32(c,param+1280+(i?4:0)):0);
        else {
            switch (i) { case 1: strcpy(text,"SD"); break; case 2: take_text(c,param+256,text,1024); break; case 4: snprintf(text,sizeof text,"%s",dir); break;
                case 5: take_text(c,param+1288,text,9); break; case 6: take_text(c,param+128,text,128); break; default: take_text(c,param,text,128); }
            length=(unsigned)strlen(text)+1;
            if (length>room[i]) length=room[i];
            memcpy(v,text,length);
        }
        LE32(e,(at-table)|(number?0x0404u:0x0204u)<<16); LE32(e+4,length); LE32(e+8,room[i]); LE32(e+12,data);
        memcpy(out+at,keys[i],strlen(keys[i])+1);
        at+=(unsigned)strlen(keys[i])+1; data+=room[i];
    }
    #undef LE32
    FILE *f=save_file(s,dir,"PARAM.SFO","wb");
    if (!f) return 0;
    int ok=fwrite(out,1,values+data,f)==values+data;
    return !fclose(f) && ok;
}
static PpuStatus save_finish(Ppu *c,Session *s,uint32_t rc) {
    if (s->save.area) heap_free(s,s->save.area);
    if (!rc) { if (s->save.store) ++s->report->saves; else ++s->report->loads; }
    memset(&s->save,0,sizeof s->save);
    return reply(c,rc);
}
static PpuStatus save_callback(Ppu *c,Session *s,uint32_t opd,int step) {
    uint32_t a=s->save.area;
    s->save.step=step;
    for (unsigned i=0;i<20;i+=4) ppu_write32(c,a+SV_RESULT+i,0);
    ppu_write32(c,a+SV_RESULT+16,s->save.user);
    PpuStatus rc=guest_call(c,s,opd,CB_SAVE,0,0);
    if (rc) return rc;
    c->gpr[3]=a+SV_RESULT; c->gpr[4]=a+SV_GET; c->gpr[5]=a+SV_SET;
    return PPU_OK;
}
static PpuStatus save_stat(Ppu *c,Session *s) {
    struct SaveJob *j=&s->save;
    uint32_t get=j->area+SV_GET,set=j->area+SV_SET;
    if (!plain_name(j->dir) || strchr(j->dir,'.')) return save_finish(c,s,SAVE_PARAM);
    char path[160];
    snprintf(path,sizeof path,SAVE_HOME "/%s",j->dir);
    memset(ppu_at(c,get,SV_SET-SV_GET),0,SV_SET-SV_GET); memset(ppu_at(c,set,SV_BYTES-SV_SET),0,SV_BYTES-SV_SET);
    VfsItem items[128]; int64_t times[3]={0};
    int n=vfs_host_list(&s->fs,path,items,128,times);
    uint64_t space=vfs_host_free(&s->fs),total=0;
    ppu_write32(c,get,space/1024>0x7fffffff?0x7fffffffu:(uint32_t)(space/1024)); ppu_write32(c,get+4,n<0);
    for (unsigned i=0;i<3;i++) put64(c,get+8+8*i,(uint64_t)times[i]);
    put_text(c,get+32,j->dir,32);
    uint32_t param=get+64,list=0,most=j->buffer?get32(c,j->buffer+4):0,room=j->buffer?get32(c,j->buffer+32):0,at=j->buffer?get32(c,j->buffer+36):0,count=0;
    if (n>=0) {
        uint8_t sfo[4096]; FILE *f=save_file(s,j->dir,"PARAM.SFO","rb");
        size_t got=f?fread(sfo,1,sizeof sfo,f):0;
        if (f) fclose(f);
        static const struct { const char *key; uint16_t at,room; } fields[]={{"TITLE",0,128},{"SUB_TITLE",128,128},{"DETAIL",256,1024},{"SAVEDATA_LIST_PARAM",1288,8}};
        unsigned type,length;
        for (unsigned i=0;i<4;i++) { const uint8_t *v=got?sfo_find(sfo,got,fields[i].key,&type,&length):NULL; for (unsigned k=0;v && k<length && k<fields[i].room;k++) set8(c,param+fields[i].at+k,v[k]); }
        const uint8_t *v=got?sfo_find(sfo,got,"ATTRIBUTE",&type,&length):NULL;
        if (v && length>=4) ppu_write32(c,param+1280,(uint32_t)v[3]<<24|(uint32_t)v[2]<<16|(uint32_t)v[1]<<8|v[0]);
    }
    list=param+SFO_BYTES; // bind, sizeKB, sysSizeKB, fileNum, fileListNum, fileList
    for (int i=0;i<n;i++) {
        total+=(items[i].size+1023)/1024;
        if (items[i].directory || !strcmp(items[i].name,"PARAM.SFO")) continue;
        static const char *const content[]={"ICON0.PNG","ICON1.PAM","PIC1.PNG","SND0.AT3"};
        uint32_t kind=1;
        for (unsigned k=0;k<4;k++) if (!strcmp(items[i].name,content[k])) kind=2+k;
        if (count<most && at && (count+1)*FILE_ENTRY<=room && ppu_at(c,at+count*FILE_ENTRY,FILE_ENTRY)) {
            uint32_t e=at+count*FILE_ENTRY;
            ppu_write32(c,e,kind); ppu_write32(c,e+4,0); put64(c,e+8,items[i].size);
            for (unsigned k=0;k<3;k++) put64(c,e+16+8*k,(uint64_t)items[i].time);
            put_text(c,e+40,items[i].name,13); set8(c,e+53,0); set8(c,e+54,0); set8(c,e+55,0);
        }
        ++count;
    }
    ppu_write32(c,list,0); ppu_write32(c,list+4,(uint32_t)total); ppu_write32(c,list+8,40); ppu_write32(c,list+12,count); ppu_write32(c,list+16,count<most?count:most); ppu_write32(c,list+20,at);
    return save_callback(c,s,j->stat,SAVE_STAT);
}
static PpuStatus save_next(Ppu *c,Session *s) { // the title asks for one file operation at a time
    uint32_t get=s->save.area+SV_GET;
    memset(ppu_at(c,s->save.area+SV_SET,64),0,64);
    ppu_write32(c,get,s->save.done);
    return save_callback(c,s,s->save.file,SAVE_FILE);
}
static PpuStatus save_returned(Ppu *c,Session *s) {
    struct SaveJob *j=&s->save;
    uint32_t a=j->area,set=a+SV_SET;
    int32_t result=(int32_t)get32(c,a+SV_RESULT);
    if (!a) return PPU_BAD_ADDRESS;
    if (result<0) return save_finish(c,s,SAVE_CBRESULT);
    switch (j->step) {
    case SAVE_FIXED: { uint32_t name=get32(c,set); if (!name) return save_finish(c,s,SAVE_PARAM); take_text(c,name,j->dir,33); return save_stat(c,s); }
    case SAVE_STAT: {
        uint32_t param=get32(c,set),again_mode=get32(c,set+4)&0xffff;
        char path[160];
        snprintf(path,sizeof path,SAVE_HOME "/%s",j->dir);
        if (j->store) {
            if (!vfs_host_folder(&s->fs,path)) return save_finish(c,s,SAVE_ACCESS);
            if (again_mode>=2) { VfsItem items[128]; int64_t t[3]; int n=vfs_host_list(&s->fs,path,items,128,t); for (int i=0;i<n;i++) if (!items[i].directory) vfs_host_remove(&s->fs,path,items[i].name); }
            if (param && !save_sfo(s,c,j->dir,param)) return save_finish(c,s,SAVE_ACCESS);
        }
        if (result) return save_finish(c,s,0);
        j->done=0;
        return save_next(c,s);
    }
    case SAVE_FILE: {
        if (result) return save_finish(c,s,0); // OK_LAST: nothing is requested any more
        static const char *const content[]={"ICON0.PNG","ICON1.PAM","PIC1.PNG","SND0.AT3"};
        uint32_t operation=get32(c,set),kind=get32(c,set+8),offset=get32(c,set+32),size=get32(c,set+36),room=get32(c,set+40),buffer=get32(c,set+44);
        char name[16];
        if (kind<2) { if (!get32(c,set+28)) return save_finish(c,s,SAVE_PARAM); take_text(c,get32(c,set+28),name,14); }
        else if (kind<6) snprintf(name,sizeof name,"%s",content[kind-2]);
        else return save_finish(c,s,SAVE_PARAM);
        if (operation>3 || (operation!=0 && !j->store)) return save_finish(c,s,SAVE_PARAM);
        if (operation==2) { char path[160]; snprintf(path,sizeof path,SAVE_HOME "/%s",j->dir); vfs_host_remove(&s->fs,path,name); j->done=0; return save_next(c,s); }
        uint32_t want=operation?size:size<room?size:room;
        uint8_t *p=want?ppu_at(c,buffer,want):NULL;
        if (want && !p) return save_finish(c,s,SAVE_PARAM);
        FILE *f=save_file(s,j->dir,name,!operation?"rb":operation==3?"r+b":"wb");
        if (!f && operation==3) f=save_file(s,j->dir,name,"wb");
        if (!f) return save_finish(c,s,operation?SAVE_ACCESS:SAVE_FAILURE);
        int ok=!offset || !fseek(f,(long)offset,SEEK_SET);
        size_t n=!ok || !want?0:operation?fwrite(p,1,want,f):fread(p,1,want,f);
        ok=!fclose(f) && ok;
        if (!operation) ppu_dirty(c,buffer,want);
        if (!ok || (operation && n!=want)) return save_finish(c,s,SAVE_ACCESS);
        j->done=(uint32_t)n;
        return save_next(c,s);
    }
    }
    return PPU_UNSUPPORTED;
}
static PpuStatus save_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint32_t id=(uint32_t)g[11];
    struct SaveJob *j=&s->save;
    if (j->area) return reply(c,SAVE_BUSY);
    struct SaveJob n={0};
    uint32_t name=0;
    switch (id) {
    case H_CELLSAVEDATAAUTOSAVE: case H_CELLSAVEDATAAUTOSAVE2: case H_CELLSAVEDATAAUTOLOAD: case H_CELLSAVEDATAAUTOLOAD2:
        name=(uint32_t)g[4]; n.buffer=(uint32_t)g[6]; n.stat=(uint32_t)g[7]; n.file=(uint32_t)g[8]; n.user=(uint32_t)g[10];
        n.store=id==H_CELLSAVEDATAAUTOSAVE || id==H_CELLSAVEDATAAUTOSAVE2;
        if (!name) return reply(c,SAVE_PARAM);
        take_text(c,name,n.dir,33); break;
    case H_CELLSAVEDATALISTAUTOSAVE: case H_CELLSAVEDATALISTAUTOLOAD: // version, dialog, list, buffer, fixed, stat, file, container | user
        n.buffer=(uint32_t)g[6]; n.fixed=(uint32_t)g[7]; n.stat=(uint32_t)g[8]; n.file=(uint32_t)g[9]; n.user=get32(c,(uint32_t)g[1]+116); n.store=id==H_CELLSAVEDATALISTAUTOSAVE; name=(uint32_t)g[5]; break;
    default: // Fixed: version, list, buffer, fixed, stat, file, container, user
        n.buffer=(uint32_t)g[5]; n.fixed=(uint32_t)g[6]; n.stat=(uint32_t)g[7]; n.file=(uint32_t)g[8]; n.user=(uint32_t)g[10]; name=(uint32_t)g[4];
        n.store=id==H_CELLSAVEDATAFIXEDSAVE || id==H_CELLSAVEDATAFIXEDSAVE2;
    }
    if (!n.stat || !n.file || (n.buffer && !pointer(c,n.buffer,40,4))) return reply(c,SAVE_PARAM);
    if (!(n.area=heap_alloc(s,SV_BYTES,16))) return reply(c,SAVE_INTERNAL);
    *j=n;
    if (!n.fixed) return save_stat(c,s);
    // The folders whose name starts with the prefix, for the title to choose from
    memset(ppu_at(c,n.area,SV_BYTES),0,SV_BYTES);
    char prefix[256]; VfsItem items[128]; int64_t t[3];
    if (get32(c,name+8)) take_text(c,get32(c,name+8),prefix,sizeof prefix); else prefix[0]=0;
    int found=vfs_host_list(&s->fs,SAVE_HOME,items,128,t); uint32_t count=0,most=n.buffer?get32(c,n.buffer):0,room=n.buffer?get32(c,n.buffer+32):0,at=n.buffer?get32(c,n.buffer+36):0;
    for (int i=0;i<found;i++) if (items[i].directory && !strncmp(items[i].name,prefix,strlen(prefix))) {
        if (count<most && at && (count+1)*48<=room && ppu_at(c,at+48*count,48)) { memset(ppu_at(c,at+48*count,48),0,48); put_text(c,at+48*count,items[i].name,32); }
        ++count;
    }
    ppu_write32(c,n.area+SV_GET,count); ppu_write32(c,n.area+SV_GET+4,count<most?count:most); ppu_write32(c,n.area+SV_GET+8,at);
    return save_callback(c,s,n.fixed,SAVE_FIXED);
}
