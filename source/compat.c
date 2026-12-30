// SPDX-License-Identifier: MIT
#include "compat.h"
#include "guest.h"
#include "loader.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
const char *const compat_states[COMPAT_STATES]={"Detectado","Cargable","Boot","Inicialización","Intro","Menú","Ingame","Jugable"};
CompatState compat_state(const Record *r) {
    static const uint8_t marks[]={0,COMPAT_MENU,COMPAT_INGAME,COMPAT_PLAYABLE,COMPAT_INTRO},seen[]={COMPAT_DETECTED,COMPAT_DETECTED,COMPAT_LOADABLE,COMPAT_BOOT,COMPAT_INIT,COMPAT_INIT,COMPAT_INIT}; // of stage: none, rejected, loads, boots, frames, draws, finished
    return (CompatState)(r->mark && r->mark<5?marks[r->mark]:seen[r->stage<7?r->stage:0]);
}
#define COPY(to,from) snprintf(to,sizeof to,"%s",(from)?(from):"")
void compat_fill(CompatEntry *e,const Title *t,const Record *r,const GuestReport *g,const ReportContext *x,const char *error,double seconds) {
    memset(e,0,sizeof *e);
    COPY(e->id,t->id); COPY(e->title,t->title); COPY(e->version,t->version); COPY(e->region,title_region(t));
    const char *end=strrchr(t->disc,'.');
    COPY(e->format,t->image || (end && !strcasecmp(end,".iso"))?"ISO":t->disc[0]?"carpeta":"ejecutable");
    e->state=compat_state(r); e->by_player=r->mark!=0; e->runs=r->runs; e->date=r->last_run;
    if (x) { COPY(e->config,x->config); COPY(e->emulator,x->version); COPY(e->commit,x->commit); }
    if (!g) return;
    COPY(e->backend,g->graphics?g->graphics:"ninguno"); COPY(e->result,report_outcome(g,error)); COPY(e->error,g->spu_error?g->spu_error:g->rsx_error[0]?g->rsx_error:error);
    size_t n=0;
    for (unsigned i=0;i<g->missing_count && i<MISSING && n+48<sizeof e->missing;i++) {
        const char *name=hle_name(g->missing[i].module,g->missing[i].nid);
        if (name) n+=(size_t)snprintf(e->missing+n,sizeof e->missing-n,"%s%s",n?" ":"",name);
        else n+=(size_t)snprintf(e->missing+n,sizeof e->missing-n,"%s%s:%08X",n?" ":"",g->missing[i].module,(unsigned)g->missing[i].nid);
    }
    e->frames=g->frames; e->seconds=(uint64_t)seconds; e->fps=seconds>0?g->frames/seconds:0; e->peak_memory=g->peak_bytes;
}
static void text(FILE *f,const char *key,const char *v,int last) {
    fprintf(f,"\"%s\":\"",key);
    for (;*v;v++) { unsigned c=(uint8_t)*v; if (c=='"' || c=='\\') fprintf(f,"\\%c",(int)c); else if (c<32) fprintf(f,"\\u%04x",c); else fputc((int)c,f); }
    fputs(last?"\"":"\",",f);
}
static void line(FILE *f,const CompatEntry *e) {
    static const char *const names[]={"detected","loadable","boot","init","intro","menu","ingame","playable"};
    fputc('{',f);
    text(f,"id",e->id,0); text(f,"title",e->title,0); text(f,"version",e->version,0); text(f,"region",e->region,0); text(f,"format",e->format,0); text(f,"state",names[e->state],0); text(f,"evidence",e->by_player?"player":"emulator",0);
    text(f,"backend",e->backend,0); text(f,"result",e->result,0); text(f,"missing",e->missing,0); text(f,"error",e->error,0); text(f,"config",e->config,0); text(f,"emulator",e->emulator,0); text(f,"commit",e->commit,0);
    fprintf(f,"\"fps\":%.2f,\"peak_memory\":%llu,\"seconds\":%llu,\"date\":%llu,\"frames\":%u,\"runs\":%u}\n",e->fps,(unsigned long long)e->peak_memory,(unsigned long long)e->seconds,(unsigned long long)e->date,e->frames,e->runs);
}
// Reads the flat objects this file writes. Unknown keys are skipped, anything malformed rejects the line.
static int read_line(const char *p,CompatEntry *e) {
    memset(e,0,sizeof *e);
    static const char *const names[]={"detected","loadable","boot","init","intro","menu","ingame","playable"};
    struct { const char *key; char *to; size_t size; } fields[]={{"id",e->id,sizeof e->id},{"title",e->title,sizeof e->title},{"version",e->version,sizeof e->version},{"region",e->region,sizeof e->region},{"format",e->format,sizeof e->format},{"backend",e->backend,sizeof e->backend},
        {"result",e->result,sizeof e->result},{"missing",e->missing,sizeof e->missing},{"error",e->error,sizeof e->error},{"config",e->config,sizeof e->config},{"emulator",e->emulator,sizeof e->emulator},{"commit",e->commit,sizeof e->commit}};
    int state=-1;
    if (*p++!='{') return 0;
    for (;;) {
        char key[24],value[600]; size_t n=0;
        if (*p++!='"') return 0;
        while (*p && *p!='"' && n+1<sizeof key) key[n++]=*p++;
        key[n]=0;
        if (*p++!='"' || *p++!=':') return 0;
        n=0;
        if (*p=='"') {
            for (p++;*p && *p!='"';p++) { char c=*p; if (c=='\\') { c=*++p; if (!c) return 0; if (c=='u') { unsigned u; if (sscanf(p+1,"%4x",&u)!=1 || strlen(p)<5) return 0; c=(char)(u<32?' ':'?'); p+=4; } } if (n+1<sizeof value) value[n++]=c; }
            if (*p++!='"') return 0;
            value[n]=0;
            for (unsigned i=0;i<sizeof fields/sizeof *fields;i++) if (!strcmp(key,fields[i].key)) snprintf(fields[i].to,fields[i].size,"%s",value);
            if (!strcmp(key,"state")) for (int i=0;i<COMPAT_STATES;i++) if (!strcmp(value,names[i])) state=i;
            if (!strcmp(key,"evidence")) e->by_player=!strcmp(value,"player");
        } else {
            char *end; double v=strtod(p,&end);
            if (end==p || !(v>=0 && v<1e18)) return 0;
            p=end;
            if (!strcmp(key,"fps")) e->fps=v; else if (!strcmp(key,"peak_memory")) e->peak_memory=(uint64_t)v; else if (!strcmp(key,"seconds")) e->seconds=(uint64_t)v;
            else if (!strcmp(key,"date")) e->date=(uint64_t)v; else if (!strcmp(key,"frames")) e->frames=(unsigned)v; else if (!strcmp(key,"runs")) e->runs=(unsigned)v;
        }
        if (*p==',') { p++; continue; }
        if (*p!='}') return 0;
        break;
    }
    if (state<0 || (!e->id[0] && !e->title[0]) || (state>COMPAT_INIT && !e->by_player)) return 0; // nobody can claim more than what was seen
    e->state=(CompatState)state;
    return 1;
}
static int safe(const char *key) { if (!*key) return 0; for (const char *p=key;*p;p++) if (!((*p>='0' && *p<='9') || (*p>='A' && *p<='Z') || (*p>='a' && *p<='z') || *p=='-' || *p=='_' || (*p=='.' && p!=key))) return 0; return 1; }
static int store(const char *root,const char *key,const char *end,const CompatEntry *e) {
    char path[400],part[400];
    snprintf(path,sizeof path,"%scompat",root); mkdir(path,0777);
    snprintf(path,sizeof path,"%scompat/%.64s%s",root,key,end); snprintf(part,sizeof part,"%scompat/%.64s.tmp",root,key);
    FILE *f=fopen(part,"w");
    if (!f) return 0;
    line(f,e);
    int ok=!ferror(f); ok=!fclose(f) && ok;
    if (ok) { remove(path); ok=!rename(part,path); }
    if (!ok) remove(part);
    return ok;
}
static int fetch(const char *path,CompatEntry *e) { char p[4096]; FILE *f=fopen(path,"r"); if (!f) return 0; int ok=fgets(p,sizeof p,f)!=NULL; fclose(f); return ok && read_line(p,e); }
int compat_save(const char *root,const Title *t,const CompatEntry *e) { char key[64]; title_key(t,key); return safe(key) && store(root,key,".json",e); }
int compat_load(const char *root,const Title *t,int other,CompatEntry *e) { char key[64],path[400]; title_key(t,key); snprintf(path,sizeof path,"%scompat/%.64s%s",root,key,other?".other":".json"); return safe(key) && fetch(path,e); }
int compat_export(const char *root,const char *file) {
    char path[600]; int n=0; snprintf(path,sizeof path,"%scompat",root);
    DIR *d=opendir(path); FILE *f=d?fopen(file,"w"):NULL;
    for (struct dirent *x;f && (x=readdir(d));) {
        const char *end=strrchr(x->d_name,'.'); static CompatEntry e;
        if (!end || strcmp(end,".json")) continue;
        snprintf(path,sizeof path,"%scompat/%.200s",root,x->d_name);
        if (fetch(path,&e)) { line(f,&e); ++n; }
    }
    if (d) closedir(d);
    if (!f) return -1;
    int bad=ferror(f); return fclose(f) || bad?-1:n;
}
int compat_import(const char *root,const char *file) {
    FILE *f=fopen(file,"r"); char p[4096]; int n=0; static CompatEntry e;
    if (!f) return -1;
    while (fgets(p,sizeof p,f)) {
        if (!read_line(p,&e)) continue;
        static Title t; char key[64];
        memset(&t,0,sizeof t); snprintf(t.id,sizeof t.id,"%s",e.id); snprintf(t.title,sizeof t.title,"%s",e.title); snprintf(t.path,sizeof t.path,"%s",e.title);
        title_key(&t,key);
        if (safe(key)) n+=store(root,key,".other",&e);
    }
    fclose(f);
    return n;
}
