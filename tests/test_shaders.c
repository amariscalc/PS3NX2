// SPDX-License-Identifier: MIT
// The shader store: background compilation, the directory, lists that load ahead and packs. Without arguments a
// stand-in compiler produces containers. With "uam2 <compiler> <spv>..." the real one compiles real modules.
#include "shader_store.h"
#include "platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n",__LINE__,#x); return 1; } } while (0)
static unsigned calls; static const char *tool;
static void *stand_in(void *u,const uint32_t *w,size_t words,int fragment,size_t *size,char **log) {
    (void)u; ++calls; platform_sleep(20000);
    if (w[0]==0xbad) { *log=strdup("refused"); return NULL; }
    uint32_t *p=calloc(1,64+words*4); p[0]=0x48534b44; p[1]=24; p[2]=64; p[3]=(uint32_t)words*4; p[4]=(uint32_t)fragment; memcpy(p+16,w,words*4);
    *size=64+words*4; return p;
}
static void *uam2(void *u,const uint32_t *w,size_t words,int fragment,size_t *size,char **log) { // the command line tool, same code as the runtime library
    (void)u; ++calls;
    char a[80],b[80],cmd[600]; snprintf(a,sizeof a,"/tmp/ps3nx2-%d.spv",(int)getpid()); snprintf(b,sizeof b,"/tmp/ps3nx2-%d.dksh",(int)getpid());
    FILE *f=fopen(a,"wb"); if (!f) return NULL;
    fwrite(w,4,words,f); fclose(f);
    snprintf(cmd,sizeof cmd,"%s -s %s -o %s %s >/dev/null 2>&1",tool,fragment?"frag":"vert",b,a);
    void *p=NULL;
    if (!system(cmd) && (f=fopen(b,"rb"))) { fseek(f,0,SEEK_END); long n=ftell(f); rewind(f); p=malloc((size_t)n); if (fread(p,1,(size_t)n,f)!=(size_t)n) { free(p); p=NULL; } else *size=(size_t)n; fclose(f); }
    if (!p) *log=strdup("uam2 failed");
    remove(a); remove(b);
    return p;
}
static void clean(const char *dir) { DIR *d=opendir(dir); if (!d) return; for (struct dirent *e;(e=readdir(d));) if (e->d_name[0]!='.') { char p[400]; snprintf(p,sizeof p,"%s/%s",dir,e->d_name); remove(p); } closedir(d); }
int main(int argc,char **argv) {
    static const char *dir="/tmp/ps3nx2-shaders",*other="/tmp/ps3nx2-shaders2",*pack="/tmp/ps3nx2.pack";
    clean(dir); clean(other);
    uint8_t *data; size_t size; ShaderStats t;
    if (argc>3 && !strcmp(argv[1],"uam2")) {
        tool=argv[2]; unsigned good=0;
        ShaderStore *s=shader_store_open(dir,"REAL",uam2,NULL,1);
        for (int i=3;i<argc;i++) {
            FILE *f=fopen(argv[i],"rb"); static uint32_t w[1<<18]; size_t n=f?fread(w,4,1<<18,f):0; if (f) fclose(f);
            int rc=n?shader_store_get(s,(uint64_t)i+1,w,n,strstr(argv[i],"frag")!=NULL,&data,&size):-1;
            if (rc==1) { ++good; free(data); } else printf("FAIL %s\n",argv[i]);
        }
        shader_store_stats(s,&t); shader_store_close(s);
        printf("%s: %u of %d SPIR-V modules became DKSH, %.1f ms each\n",good==(unsigned)argc-3?"PASS":"FAIL",good,argc-3,t.compiled?(double)t.compile_us/1000/t.compiled:0);
        return good!=(unsigned)argc-3;
    }
    uint32_t w[8]={1,2,3,4,5,6,7,8},bad[2]={0xbad,0};
    ShaderStore *s=shader_store_open(dir,"TEST00001",stand_in,NULL,0);
    CHECK(s);
    uint64_t t0=platform_microseconds();
    CHECK(shader_store_get(s,10,w,8,0,&data,&size)==0 && shader_store_get(s,11,w,8,1,&data,&size)==0 && shader_store_get(s,12,bad,2,1,&data,&size)==0);
    CHECK(platform_microseconds()-t0<15000); // the caller did not wait for a compilation
    int rc; for (unsigned i=0;!(rc=shader_store_get(s,10,w,8,0,&data,&size)) && i<1000;i++) platform_sleep(1000);
    CHECK(rc==1 && size==96 && !memcmp(data+64,w,32)); free(data);
    for (unsigned i=0;!(rc=shader_store_get(s,12,bad,2,1,&data,&size)) && i<1000;i++) platform_sleep(1000);
    CHECK(rc==-1);
    for (unsigned i=0;!shader_store_idle(s) && i<1000;i++) platform_sleep(1000);
    shader_store_stats(s,&t); CHECK(t.compiled==2 && t.failed==1 && !strcmp(t.error,"refused") && !t.loaded);
    CHECK(shader_store_get(s,11,w,8,1,&data,&size)==1); free(data);
    CHECK(shader_store_get(s,11,w,8,1,&data,&size)==0); // asked again: from the directory
    for (unsigned i=0;!shader_store_idle(s) && i<1000;i++) platform_sleep(1000);
    shader_store_close(s);
    // The next start of the same title finds everything ready
    calls=0; s=shader_store_open(dir,"TEST00001",stand_in,NULL,0);
    for (unsigned i=0;!shader_store_idle(s) && i<1000;i++) platform_sleep(1000);
    shader_store_stats(s,&t); CHECK(t.preloaded==2 && !calls);
    CHECK(shader_store_get(s,10,w,8,0,&data,&size)==1 && shader_store_get(s,11,w,8,1,&(uint8_t*){NULL},&(size_t){0})==1); free(data);
    shader_store_close(s);
    CHECK(shader_pack_export(dir,pack)==2 && shader_pack_import(pack,other)==2);
    // Damage: a truncated shader is not used, a damaged pack stops at the damage
    char path[300]; snprintf(path,sizeof path,"%s/%016llx.dksh",other,10ull); CHECK(!truncate(path,40));
    calls=0; s=shader_store_open(other,NULL,stand_in,NULL,1);
    CHECK(shader_store_get(s,10,w,8,0,&data,&size)==1 && calls==1 && size==96); free(data);
    CHECK(shader_store_get(s,11,w,8,1,&data,&size)==1 && calls==1); free(data);
    shader_store_close(s);
    FILE *f=fopen(pack,"r+b"); fseek(f,-3,SEEK_END); int c=fgetc(f); fseek(f,-1,SEEK_CUR); fputc(c^1,f); fclose(f);
    CHECK(shader_pack_import(pack,other)==1);
    CHECK(shader_pack_import("/dev/null",other)==-1);
    puts("PASS: shaders compile in the background, persist, load ahead and move in packs");
    return 0;
}
