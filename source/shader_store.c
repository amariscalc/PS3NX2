// SPDX-License-Identifier: MIT
#include "shader_store.h"
#include "host_lock.h"
#include "platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
enum { ENTRIES=4096, FREE=0, WANTED, WORKING, DONE, FAILED, TAKEN, LARGEST=16<<20 };
typedef struct { uint64_t key; uint32_t state; int fragment,ahead; uint32_t *spirv; size_t words; uint8_t *data; size_t size; } Entry;
struct ShaderStore {
    char directory[200],list[260];
    ShaderCompiler compile; void *user; int wait;
    HostLock lock; PlatformThread *thread; uint32_t quit;
    Entry entry[ENTRIES]; ShaderStats stats;
};
static uint8_t *read_file(const char *path,size_t *size) {
    FILE *f=fopen(path,"rb"); uint8_t *p=NULL; long n=0;
    if (!f) return NULL;
    if (!fseek(f,0,SEEK_END) && (n=ftell(f))>=24 && n<=LARGEST && !fseek(f,0,SEEK_SET) && (p=malloc((size_t)n)) && fread(p,1,(size_t)n,f)!=(size_t)n) { free(p); p=NULL; }
    fclose(f);
    *size=p?(size_t)n:0;
    return p;
}
static int write_file(const char *directory,uint64_t key,const void *p,size_t n) { // whole or not at all
    char part[260],path[260];
    snprintf(part,sizeof part,"%s/%016llx.tmp",directory,(unsigned long long)key); snprintf(path,sizeof path,"%s/%016llx.dksh",directory,(unsigned long long)key);
    FILE *f=fopen(part,"wb");
    if (!f) return 0;
    int ok=fwrite(p,1,n,f)==n;
    ok=!fclose(f) && ok;
    if (ok) { remove(path); ok=!rename(part,path); }
    if (!ok) remove(part);
    return ok;
}
static int container(const uint8_t *p,size_t n) { // magic, header, control and code sizes that add up
    uint32_t h[4];
    if (n<24) return 0;
    memcpy(h,p,16);
    return h[0]==0x48534b44 && h[1]==24 && h[2]>=24 && h[2]<=n && h[3] && h[3]==n-h[2];
}
static Entry *find(ShaderStore *s,uint64_t key,int make) {
    size_t i=(size_t)(key^key>>17)%ENTRIES;
    for (unsigned n=0;n<ENTRIES;n++,i=(i+1)%ENTRIES) { Entry *e=s->entry+i; if (e->state && e->key==key) return e; if (!e->state) return make?e:NULL; }
    return NULL;
}
static int step(ShaderStore *s) {
    host_lock(&s->lock,2);
    Entry *e=NULL;
    for (unsigned i=0;i<ENTRIES;i++) if (s->entry[i].state==WANTED) { e=s->entry+i; if (!e->ahead) break; } // what is needed now goes first
    if (!e) { host_unlock(&s->lock); return 0; }
    e->state=WORKING;
    uint64_t key=e->key; uint32_t *w=e->spirv; size_t words=e->words; int fragment=e->fragment;
    host_unlock(&s->lock);
    char path[260]; size_t size=0; char *log=NULL; int fresh=0;
    snprintf(path,sizeof path,"%s/%016llx.dksh",s->directory,(unsigned long long)key);
    uint8_t *data=read_file(path,&size);
    if (data && !container(data,size)) { free(data); data=NULL; remove(path); }
    uint64_t from=platform_microseconds();
    if (!data && w && s->compile) {
        fresh=1; data=s->compile(s->user,w,words,fragment,&size,&log);
        if (data && !container(data,size)) { free(data); data=NULL; }
        if (data) write_file(s->directory,key,data,size);
    }
    uint64_t took=platform_microseconds()-from;
    host_lock(&s->lock,2);
    if (fresh) { s->stats.compile_us+=took; if (data) ++s->stats.compiled; else { ++s->stats.failed; snprintf(s->stats.error,sizeof s->stats.error,"%s",log?log:"no binary"); } } else if (data) ++s->stats.loaded;
    free(e->spirv); e->spirv=NULL; e->data=data; e->size=size;
    if (data) { if (e->ahead) ++s->stats.preloaded; __atomic_store_n(&e->state,DONE,__ATOMIC_RELEASE); }
    else if (e->ahead && !w) e->state=TAKEN; // listed but no longer on disk
    else e->state=FAILED;
    host_unlock(&s->lock);
    free(log);
    return 1;
}
static void work(void *user) { ShaderStore *s=user; while (!__atomic_load_n(&s->quit,__ATOMIC_ACQUIRE)) if (!step(s)) platform_sleep(1000); }
ShaderStore *shader_store_open(const char *directory,const char *title,ShaderCompiler compile,void *user,int wait) {
    ShaderStore *s=calloc(1,sizeof *s);
    if (!s) return NULL;
    snprintf(s->directory,sizeof s->directory,"%s",directory); s->compile=compile; s->user=user; s->wait=wait;
    mkdir(directory,0777);
    if (title && *title) {
        snprintf(s->list,sizeof s->list,"%s/%.40s.list",directory,title);
        FILE *f=fopen(s->list,"r"); unsigned long long key;
        if (f) { for (unsigned n=0;n<ENTRIES/2 && fscanf(f,"%llx",&key)==1;n++) { Entry *e=key?find(s,key,1):NULL; if (e && !e->state) *e=(Entry){.key=key,.state=WANTED,.ahead=1}; } fclose(f); }
    }
    s->thread=platform_thread_stack(work,s,1,PLATFORM_COMPUTE,16u<<20); // the compiler recurses deeply
    if (!s->thread) s->wait=1;
    return s;
}
int shader_store_get(ShaderStore *s,uint64_t key,const uint32_t *w,size_t words,int fragment,uint8_t **data,size_t *size) {
    for (;;) {
        host_lock(&s->lock,1);
        Entry *e=find(s,key,1);
        if (!e) { host_unlock(&s->lock); return -1; }
        if (!e->state || e->state==TAKEN || (e->state==WANTED && !e->spirv)) { // TAKEN: asked for again after the device forgot it
            int listed=e->state!=FREE; uint32_t *copy=malloc(words*4);
            if (!copy) { host_unlock(&s->lock); return -1; }
            memcpy(copy,w,words*4);
            *e=(Entry){.key=key,.state=WANTED,.fragment=fragment,.spirv=copy,.words=words};
            if (!listed && s->list[0]) { FILE *f=fopen(s->list,"a"); if (f) { fprintf(f,"%016llx\n",(unsigned long long)key); fclose(f); } }
        }
        int rc=0;
        if (e->state==DONE) { *data=e->data; *size=e->size; e->data=NULL; e->state=TAKEN; rc=1; } else if (e->state==FAILED) rc=-1;
        host_unlock(&s->lock);
        if (rc || !s->wait) return rc;
        if (!s->thread) step(s); else platform_sleep(200);
    }
}
void shader_store_stats(ShaderStore *s,ShaderStats *out) {
    host_lock(&s->lock,1);
    *out=s->stats; out->pending=0;
    for (unsigned i=0;i<ENTRIES;i++) out->pending+=s->entry[i].state==WANTED || s->entry[i].state==WORKING;
    host_unlock(&s->lock);
}
int shader_store_idle(ShaderStore *s) { ShaderStats t; shader_store_stats(s,&t); return !t.pending; }
void shader_store_close(ShaderStore *s) {
    if (!s) return;
    __atomic_store_n(&s->quit,1,__ATOMIC_RELEASE);
    if (s->thread) platform_join(s->thread);
    for (unsigned i=0;i<ENTRIES;i++) { free(s->entry[i].spirv); free(s->entry[i].data); }
    free(s);
}
// Pack: "PS3NX2SP", version, count, then key, size, FNV-1a and data of each shader. Little endian.
static uint64_t sum(const uint8_t *p,size_t n) { uint64_t h=UINT64_C(14695981039346656037); while (n--) h=(h^*p++)*UINT64_C(1099511628211); return h; }
int shader_pack_export(const char *directory,const char *file) {
    DIR *d=opendir(directory); FILE *f=d?fopen(file,"wb"):NULL; uint32_t head[2]={1,0}; int ok=f!=NULL;
    if (ok) ok=fwrite("PS3NX2SP",1,8,f)==8 && fwrite(head,4,2,f)==2;
    for (struct dirent *e;ok && (e=readdir(d));) {
        unsigned long long key; char tail[8]="",path[480]; size_t n;
        if (sscanf(e->d_name,"%16llx.%7s",&key,tail)!=2 || strcmp(tail,"dksh")) continue;
        snprintf(path,sizeof path,"%s/%s",directory,e->d_name);
        uint8_t *p=read_file(path,&n);
        if (!p || !container(p,n)) { free(p); continue; }
        uint64_t row[3]={key,n,sum(p,n)};
        ok=fwrite(row,8,3,f)==3 && fwrite(p,1,n,f)==n; free(p); head[1]+=ok;
    }
    if (f) { if (ok) ok=!fseek(f,8,SEEK_SET) && fwrite(head,4,2,f)==2; ok=!fclose(f) && ok; if (!ok) remove(file); }
    if (d) closedir(d);
    return ok?(int)head[1]:-1;
}
int shader_pack_import(const char *file,const char *directory) {
    FILE *f=fopen(file,"rb"); char magic[8]; uint32_t head[2]; int kept=0;
    if (!f) return -1;
    if (fread(magic,1,8,f)!=8 || memcmp(magic,"PS3NX2SP",8) || fread(head,4,2,f)!=2 || head[0]!=1) { fclose(f); return -1; }
    mkdir(directory,0777);
    for (uint32_t i=0;i<head[1];i++) {
        uint64_t row[3]; uint8_t *p;
        if (fread(row,8,3,f)!=3 || row[1]<24 || row[1]>LARGEST || !(p=malloc((size_t)row[1]))) break;
        int good=fread(p,1,(size_t)row[1],f)==row[1] && sum(p,(size_t)row[1])==row[2] && container(p,(size_t)row[1]);
        if (good) kept+=write_file(directory,row[0],p,(size_t)row[1]);
        free(p);
        if (!good) break;
    }
    fclose(f);
    return kept;
}
