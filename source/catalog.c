// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "iso9660.h"
#include <stdio.h>
#include <dirent.h>
#include <strings.h>
#include <string.h>
#include <stdlib.h>
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 1024
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

static unsigned le16(const uint8_t *p) {return p[0]|((unsigned)p[1]<<8);}
static unsigned le32(const uint8_t *p) {return le16(p)|(le16(p+2)<<16);}
int parse_sfo(Title *t,const uint8_t *b,size_t n) {
    if(n<20 || memcmp(b,"\0PSF",4)) return 0;
    size_t keys=le32(b+8),data=le32(b+12),count=le32(b+16);
    if(count>256 || keys<20+16*count || keys>data || data>n) return 0;
    char title[128]={0},id[24]={0},ver[24]={0},cat[8]={0};
    for(size_t i=0;i<count;i++) {
        const uint8_t *e=b+20+16*i;
        size_t k=le16(e),len=le32(e+4),off=le32(e+12);
        if(k>=data-keys || !memchr(b+keys+k,0,data-keys-k) ||
           off>n-data || len>n-data-off || len>le32(e+8)) return 0;
        if(le16(e+2)!=0x204 || !len) continue;
        const char *key=(const char*)b+keys+k,*v=(const char*)b+data+off;
        if(!memchr(v,0,len)) return 0;
        if(!strcmp(key,"TITLE")) snprintf(title,sizeof title,"%.127s",v);
        if(!strcmp(key,"TITLE_ID")) snprintf(id,sizeof id,"%.23s",v);
        if(!strcmp(key,"APP_VER")) snprintf(ver,sizeof ver,"%.23s",v);
        if(!strcmp(key,"CATEGORY")) snprintf(cat,sizeof cat,"%.7s",v);
    }
    if(*title) strcpy(t->title,title);
    strcpy(t->id,id); strcpy(t->version,ver); strcpy(t->category,cat);
    return 1;
}

static uint8_t *read_asset(const char *dir,const char *name,long cap,size_t *size) {
    char path[512];
    int k=snprintf(path,sizeof path,"%s/%s",dir,name);
    if(k<0 || (size_t)k>=sizeof path) return NULL;
    IsoExtent e={0};
    int image=iso_name(dir);
    FILE *f=image?iso_open_member(dir,name,&e):fopen(path,"rb");
    if(!f) return NULL;
    uint8_t *buf=NULL;
    if(image || !fseek(f,0,SEEK_END)) {
        long n=image?(long)e.size:ftell(f);
        if(n>0 && n<=cap && (image || !fseek(f,0,SEEK_SET))) {
            buf=malloc((size_t)n);
            if(buf && fread(buf,1,(size_t)n,f)!=(size_t)n) {free(buf);buf=NULL;}
            *size=(size_t)n;
        }
    }
    fclose(f);
    return buf;
}

static void artwork(Title *t) {
    size_t n=0;
    uint8_t *buf=read_asset(t->disc,"ICON0.PNG",2097152,&n);
    if(!buf) return;
    int w,h,c;
    uint8_t *img=stbi_load_from_memory(buf,(int)n,&w,&h,&c,4);
    free(buf);
    if(!img) return;
    int dw=COVER_W,dh=h*dw/w;
    if(dh>COVER_H) {dh=COVER_H;dw=w*dh/h;}
    for(int y=0;y<dh;y++) for(int x=0;x<dw;x++)
        memcpy(t->cover[y+(COVER_H-dh)/2][x+(COVER_W-dw)/2],img+4*((y*h/dh)*w+x*w/dw),4);
    t->image=dw>0 && dh>0;
    stbi_image_free(img);
}
#include "elf64.h"
#include "self.h"
#include "self_info.inc"
// A decrypted executable supplied by the user: <TITLE_ID>.ELF or <image name>.ELF
// in the same folder as the image.
static int external_boot(Title *t) {
    const char *slash=strrchr(t->disc,'/'),*dot=strrchr(t->disc,'.');
    int folder=slash?(int)(slash-t->disc+1):0,stem=dot?(int)(dot-t->disc):0;
    for (unsigned i=0;i<4;i++) {
        char path[512];
        const char *ext=i&1?".elf":".ELF";
        if (i<2 && !*t->id) continue;
        int n=i<2?snprintf(path,sizeof path,"%.*s%s%s",folder,t->disc,t->id,ext):snprintf(path,sizeof path,"%.*s%s",stem,t->disc,ext);
        if (n<=0 || (size_t)n>=sizeof path) continue;
        FILE *f=fopen(path,"rb");
        if (!f) continue;
        uint8_t h[64]={0};
        int ok=fread(h,1,64,f)==64 && !memcmp(h,"\177ELF\2\2",6) && !h[18] && h[19]==21 && !fseek(f,0,SEEK_END);
        long size=ok?ftell(f):0;
        fclose(f);
        if (!ok) continue;
        strcpy(t->path,path);
        t->boot_bytes=(uint64_t)size;
        t->runnable=1;
        return 1;
    }
    return 0;
}
void catalog_iso(Title *t,const char *path) {
    memset(t,0,sizeof *t);
    if (strlen(path)>=sizeof t->disc) {
        strcpy(t->diagnostic,"ISO: path too long");
        return;
    }
    strcpy(t->disc,path);
    FILE *f=fopen(path,"rb");
    if (!f) { strcpy(t->diagnostic,"ISO: open failed"); return; }
    IsoVolume v;
    const char *reason=iso_mount(&v,f);
    t->volume_bytes=v.limit;
    if (!reason) {
        const char *files[]={"USRDIR/BOOT.ELF","USRDIR/EBOOT.BIN"};
        reason="ISO: no readable boot file";
        for (unsigned i=0;i<2;i++) {
            IsoExtent e;
            if (!iso_find(&v,files[i],&e)) continue;
            uint8_t h[32];
            t->boot_report[0]=0;
            strcpy(t->path,files[i]);
            t->boot_bytes=e.size;
            if (e.size<sizeof h || !iso_fetch(&v,e.start,h,sizeof h)) {
                reason="ISO: truncated boot header"; continue;
            }
            if (!memcmp(h,"SCE\0",4)) {
                inspect_self(&v,e,t->boot_report,sizeof t->boot_report);
                if (self_encrypted(h,32)) reason="Encrypted SELF. Add a decrypted ELF named after the title ID";
                else if (e.size>64*1024*1024) reason="SELF exceeds 64 MiB guest limit";
                else { t->runnable=1; reason="Development SELF candidate"; break; }
            }
            else if (memcmp(h,"\177ELF",4)) reason="Unknown boot format";
            else if (h[4]!=2 || h[5]!=2 || h[18] || h[19]!=21) reason="Expected big-endian PPC64 ELF";
            else if (e.size>64*1024*1024) reason="ELF exceeds 64 MiB guest limit";
            else { t->runnable=1; reason="PPC64 ELF candidate"; break; }
        }
        size_t size=0;
        uint8_t *sfo=read_asset(path,"PARAM.SFO",262144,&size);
        if (sfo) { parse_sfo(t,sfo,size); free(sfo); }
        artwork(t);
        if (!t->runnable && external_boot(t)) reason="Decrypted PPC64 ELF supplied beside the image";
    }
    fclose(f);
    snprintf(t->diagnostic,sizeof t->diagnostic,"%s",reason);
}
static int clean(const char *s) {
    return *s && s[0]!='.' && !strpbrk(s,"/:\\");
}
static int exists(const char *path) {
    FILE *f=fopen(path,"rb");
    if(!f) return 0;
    fclose(f);
    return 1;
}
static int compare_title(const void *a,const void *b) {
    const Title *x=a,*y=b;
    if(!*x->disc != !*y->disc) return *x->disc?1:-1;
    return strcasecmp(x->title,y->title);
}
unsigned catalog_scan(Title *list,const char *root) {
    memset(list,0,CATALOG_MAX*sizeof(*list));
    unsigned used=0;
    const char *dirs[]={"","homebrew/","homebrew/psl1ght/","games/"};
    for(unsigned d=0;d<4;d++) {
        char base[128];
        if(snprintf(base,sizeof base,"%s%s",root,dirs[d])>=(int)sizeof base) continue;
        DIR *dir=opendir(base);
        if(!dir) continue;
        struct dirent *e;
        while(used<CATALOG_MAX && (e=readdir(dir))) {
            const char *name=e->d_name;
            size_t len=strlen(name);
            if(!clean(name) || len>=128) continue;
            Title *t=list+used;
            if (iso_name(name)) {
                char path[256];
                snprintf(path,sizeof path,"%s%.127s",base,name);
                catalog_iso(t,path);
            } else if(d<3) {
                if(len<5 || (strcasecmp(name+len-4,".elf") && strcasecmp(name+len-5,".self"))) continue;
                snprintf(t->path,sizeof t->path,"%s%.127s",base,name);
                t->runnable=1;
            } else {
                snprintf(t->disc,sizeof t->disc,"%s%.127s/PS3_GAME",base,name);
                size_t size=0;
                uint8_t *sfo=read_asset(t->disc,"PARAM.SFO",262144,&size);
                snprintf(t->path,sizeof t->path,"%s/USRDIR/BOOT.ELF",t->disc);
                t->runnable=exists(t->path);
                if (!t->runnable) { // as it came from its tools. The loader says whether it can be read
                    snprintf(t->path,sizeof t->path,"%s/USRDIR/EBOOT.BIN",t->disc);
                    t->runnable=exists(t->path);
                    if (!t->runnable) snprintf(t->path,sizeof t->path,"%s/USRDIR/BOOT.ELF",t->disc);
                }
                if(!sfo && !t->runnable) {memset(t,0,sizeof *t);continue;}
                if(sfo) {parse_sfo(t,sfo,size);free(sfo);}
                artwork(t);
            }
            if(!*t->title) memcpy(t->title,name,len+1);
            ++used;
        }
        closedir(dir);
    }
    qsort(list,used,sizeof(*list),compare_title);
    return used;
}
