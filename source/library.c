// SPDX-License-Identifier: MIT
#include "library.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
const char *const library_sorts[SORTS]={"Nombre","Recientes","Tiempo jugado","Estado"};
void title_key(const Title *t,char out[64]) {
    const char *slash=strrchr(t->path,'/'),*name=t->id[0]?t->id:slash?slash+1:t->path;
    unsigned n=0;
    for (;*name && n<63;name++) out[n++]=(*name>='0' && *name<='9') || (*name>='A' && *name<='Z') || (*name>='a' && *name<='z') || *name=='-' || *name=='.'?*name:'_';
    out[n]=0;
}
const char *title_region(const Title *t) {
    if (strlen(t->id)!=9) return "";
    switch (t->id[2]) { case 'U': return "América"; case 'E': return "Europa"; case 'J': return "Japón"; case 'K': return "Corea"; case 'A': case 'H': return "Asia"; case 'I': return "Internacional"; default: return ""; }
}
static void file_name(const char *root,const Title *t,char *out,size_t n) { char key[64]; title_key(t,key); snprintf(out,n,"%sstatus/%s.txt",root,key); }
int record_load(Record *r,const char *root,const Title *t) {
    char path[600],line[160];
    memset(r,0,sizeof *r);
    file_name(root,t,path,sizeof path);
    FILE *f=fopen(path,"r");
    if (!f) return 0;
    // The first two lines are what alpha.15 and alpha.16 wrote: stage and outcome.
    for (unsigned i=0;fgets(line,sizeof line,f);i++) {
        line[strcspn(line,"\r\n")]=0;
        unsigned long long v; char key[24];
        if (i==0) { unsigned s=(unsigned)strtoul(line,NULL,10); r->stage=s<=6?(uint8_t)s:0; }
        else if (i==1) snprintf(r->outcome,sizeof r->outcome,"%.95s",line);
        else if (sscanf(line,"%23[a-z_]=%llu",key,&v)==2) {
            if (!strcmp(key,"mark") && v<5) r->mark=(uint8_t)v;
            else if (!strcmp(key,"favorite")) r->favorite=v!=0;
            else if (!strcmp(key,"runs")) r->runs=(unsigned)v;
            else if (!strcmp(key,"last_run")) r->last_run=v;
            else if (!strcmp(key,"seconds")) r->seconds=v;
        }
    }
    fclose(f);
    return 1;
}
int record_save(const Record *r,const char *root,const Title *t) {
    char path[600],part[610];
    snprintf(path,sizeof path,"%sstatus",root); mkdir(path,0777);
    file_name(root,t,path,sizeof path); snprintf(part,sizeof part,"%s.tmp",path);
    FILE *f=fopen(part,"w");
    if (!f) return 0;
    fprintf(f,"%u\n%s\nmark=%u\nfavorite=%u\nruns=%u\nlast_run=%llu\nseconds=%llu\n",r->stage,r->outcome,r->mark,r->favorite,r->runs,(unsigned long long)r->last_run,(unsigned long long)r->seconds);
    int ok=!ferror(f);
    ok=!fclose(f) && ok;
    if (ok) { remove(path); ok=!rename(part,path); }
    if (!ok) remove(part);
    return ok;
}
void record_run(Record *r,ReportStage stage,const char *outcome,uint64_t now,uint64_t seconds) {
    r->stage=(uint8_t)(stage+1); ++r->runs; r->last_run=now; r->seconds+=seconds;
    snprintf(r->outcome,sizeof r->outcome,"%.95s",outcome);
    if (stage<REPORT_DRAWS) r->mark=0; // a mark needs a run that still draws
}
static int mark_rank(const Record *r) { return r->mark==4?1:r->mark?r->mark+1:0; } // the intro comes before the menu
const char *record_state(const Record *r) {
    static const char *stages[]={"Detectado","Rechazado","Ejecutable reconocido","Carga iniciada","Salida gráfica","Dibuja","Ejecución completa"},*marks[]={"","Menú (marcado)","En juego (marcado)","Jugable (marcado)","Intro (marcado)"};
    return r->mark?marks[r->mark<5?r->mark:0]:stages[r->stage<7?r->stage:0];
}
static int contains(const char *text,const char *want) {
    size_t n=strlen(want);
    for (;*text;text++) if (!strncasecmp(text,want,n)) return 1;
    return !n;
}
static const Title *sort_titles; static const Record *sort_records; static LibrarySort sort_by;
static int compare(const void *x,const void *y) {
    unsigned i=*(const unsigned*)x,j=*(const unsigned*)y;
    const Record *a=sort_records+i,*b=sort_records+j;
    if (a->favorite!=b->favorite) return b->favorite-a->favorite;
    int64_t d=sort_by==SORT_RECENT?(int64_t)(b->last_run-a->last_run):sort_by==SORT_TIME?(int64_t)(b->seconds-a->seconds):sort_by==SORT_STATE?(mark_rank(b)*8+b->stage)-(mark_rank(a)*8+a->stage):0;
    if (d) return d<0?-1:1;
    int c=strcasecmp(sort_titles[i].title,sort_titles[j].title);
    return c?c:(i>j)-(i<j);
}
unsigned library_order(const Title *t,const Record *r,unsigned count,LibrarySort sort,int only,const char *search,unsigned out[CATALOG_MAX]) {
    unsigned n=0;
    for (unsigned i=0;i<count;i++) if ((!only || r[i].favorite) && (!search || contains(t[i].title,search) || contains(t[i].id,search))) out[n++]=i;
    sort_titles=t; sort_records=r; sort_by=sort;
    qsort(out,n,sizeof *out,compare);
    return n;
}
unsigned long long title_saves(const char *root,const Title *t,unsigned *folders) {
    char base[600]; unsigned long long total=0;
    *folders=0;
    if (strlen(t->id)<9) return 0;
    snprintf(base,sizeof base,"%sdev_hdd0/home/00000001/savedata",root);
    DIR *d=opendir(base);
    if (!d) return 0;
    for (struct dirent *e;(e=readdir(d));) {
        if (strncmp(e->d_name,t->id,9)) continue;
        char path[1100]; snprintf(path,sizeof path,"%s/%.255s",base,e->d_name);
        DIR *s=opendir(path);
        if (!s) continue;
        ++*folders;
        for (struct dirent *k;(k=readdir(s));) { char file[1400]; struct stat st; snprintf(file,sizeof file,"%s/%.255s",path,k->d_name); if (!stat(file,&st) && S_ISREG(st.st_mode)) total+=(unsigned long long)st.st_size; }
        closedir(s);
    }
    closedir(d);
    return total;
}
ShaderStore shader_store(const char *root,int clear) {
    ShaderStore r={0};
    for (int waiting=0;waiting<2;waiting++) {
        char base[600]; snprintf(base,sizeof base,"%sshaders%s",root,waiting?"/pending":"");
        DIR *d=opendir(base);
        if (!d) continue;
        for (struct dirent *e;(e=readdir(d));) {
            const char *end=strrchr(e->d_name,'.');
            if (!end || strcmp(end,waiting?".spv":".dksh")) continue;
            char file[900]; struct stat st; snprintf(file,sizeof file,"%s/%.255s",base,e->d_name);
            if (stat(file,&st)) continue;
            if (waiting && clear && !remove(file)) continue;
            if (waiting) ++r.pending; else ++r.ready;
            r.bytes+=(unsigned long long)st.st_size;
        }
        closedir(d);
    }
    return r;
}
int history_add(const char *root,const GuestReport *r,const char *error,const ReportContext *x,unsigned *number) {
    char path[600]; unsigned n=0;
    snprintf(path,sizeof path,"%shistory",root); mkdir(path,0777);
    snprintf(path,sizeof path,"%shistory/next.txt",root);
    FILE *f=fopen(path,"r");
    if (f) { if (fscanf(f,"%u",&n)!=1) n=0; fclose(f); }
    if ((f=fopen(path,"w"))) { fprintf(f,"%u\n",n+1); fclose(f); }
    *number=n;
    snprintf(path,sizeof path,"%shistory/run-%02u.txt",root,n%HISTORY_KEEP);
    if (!(f=fopen(path,"w"))) return 0;
    fprintf(f,"run=%u\nPS3NX2 %s (%s) %s\nboot=%s\nconfig=%s\n",n,x->version,x->commit,x->title,x->boot,x->config);
    report_write(f,r,error);
    int ok=!ferror(f);
    ok=!fclose(f) && ok;
    snprintf(path,sizeof path,"%shistory/run-%02u.json",root,n%HISTORY_KEEP);
    if (!(f=fopen(path,"w"))) return 0;
    report_json(f,r,error,x);
    ok=!ferror(f) && ok;
    return !fclose(f) && ok;
}
int history_export(const char *root,const char *name,const char *const *files,unsigned count,char out[256]) {
    char path[600];
    snprintf(path,sizeof path,"%sexport",root); mkdir(path,0777);
    snprintf(out,256,"%.120sexport/%.100s.txt",root,name);
    FILE *f=fopen(out,"w");
    if (!f) return 0;
    for (unsigned i=0;i<count;i++) {
        snprintf(path,sizeof path,"%s%s",root,files[i]);
        FILE *in=fopen(path,"rb");
        fprintf(f,"===== %s%s\n",files[i],in?"":" (no existe)");
        if (!in) continue;
        // Logs grow: the end is what matters
        if (!fseek(in,0,SEEK_END) && ftell(in)>262144) fseek(in,-262144,SEEK_END); else fseek(in,0,SEEK_SET);
        char block[4096]; size_t n;
        while ((n=fread(block,1,sizeof block,in))) fwrite(block,1,n,f);
        fputc('\n',f);
        fclose(in);
    }
    int ok=!ferror(f);
    return !fclose(f) && ok;
}
unsigned perf_size(const PerfLog *p) { return p->count<PERF_SAMPLES?p->count:PERF_SAMPLES; }
const PerfSample *perf_at(const PerfLog *p,unsigned i) { return p->at+(p->count<PERF_SAMPLES?i:(p->count+i)%PERF_SAMPLES); }
void perf_add(PerfLog *p,const PerfSample *s) { p->at[p->count++%PERF_SAMPLES]=*s; }
