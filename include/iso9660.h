// SPDX-License-Identifier: MIT
// Read-only ISO 9660 primary volume. Each handle is scoped to one contiguous file.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <limits.h>
typedef struct { uint64_t start,size; unsigned flags; } IsoExtent;
typedef struct { FILE *file; uint64_t limit; IsoExtent game; } IsoVolume;
static inline int iso_name(const char *p) {
    size_t n=p?strlen(p):0;
    return n>4 && !strcasecmp(p+n-4,".iso");
}
static inline uint32_t iso32(const uint8_t *p) {
    return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static inline int iso_seek(FILE *f,uint64_t pos) {
    return pos<=LONG_MAX && !fseek(f,(long)pos,SEEK_SET);
}
static inline int iso_fetch(IsoVolume *v,uint64_t pos,void *out,size_t n) {
    return pos<=v->limit && n<=v->limit-pos && iso_seek(v->file,pos) &&
           fread(out,1,n,v->file)==n;
}
static inline int iso_record(IsoVolume *v,const uint8_t *p,IsoExtent *e) {
    if (p[0]<34 || p[1] || !p[32] || p[32]>p[0]-33 || p[26] || p[27] || (p[25]&0x80))
        return 0;
    e->start=(uint64_t)iso32(p+2)*2048;
    e->size=iso32(p+10);
    e->flags=p[25];
    return e->start<=v->limit && e->size<=v->limit-e->start;
}
static inline int iso_child(IsoVolume *v,IsoExtent dir,const char *name,size_t n,IsoExtent *out) {
    if (!(dir.flags&2) || !n || n>221 || dir.size>8*1024*1024) return 0;
    uint8_t buf[2048];
    for (uint64_t off=0;off<dir.size;off+=2048) {
        size_t len=dir.size-off<2048?(size_t)(dir.size-off):2048;
        if (!iso_fetch(v,dir.start+off,buf,len)) return 0;
        for (size_t i=0;i<len && buf[i];i+=buf[i]) {
            const uint8_t *p=buf+i;
            if (p[0]>len-i || p[0]<34 || p[32]>p[0]-33) return 0;
            size_t k=p[32];
            if (k>=2 && p[33+k-2]==';' && p[33+k-1]=='1') k-=2;
            if (k && p[33+k-1]=='.') --k;
            if (k==n && !strncasecmp((const char *)p+33,name,n))
                return iso_record(v,p,out);
        }
    }
    return 0;
}
static inline const char *iso_mount(IsoVolume *v,FILE *f) {
    *v=(IsoVolume){.file=f};
    if (fseek(f,0,SEEK_END)) return "ISO: seek failed";
    long size=ftell(f);
    if (size<17*2048) return "ISO: truncated or invalid size";
    v->limit=(uint64_t)size;
    uint8_t sector[2048];
    int udf=0;
    for (unsigned i=16;i<48;i++) {
        if (!iso_fetch(v,i*2048,sector,2048)) break;
        if (!memcmp(sector+1,"NSR0",4)) udf=1;
        if (memcmp(sector+1,"CD001",5) || sector[0]!=1 || sector[6]!=1) continue;
        if (sector[128] || sector[129]!=8) return "ISO: unsupported block size";
        uint64_t bytes=(uint64_t)iso32(sector+80)*2048;
        if (bytes>v->limit || bytes<17*2048) return "ISO: invalid volume length";
        v->limit=bytes;
        IsoExtent root;
        if (!iso_record(v,sector+156,&root) || !(root.flags&2)) return "ISO: invalid root";
        if (!iso_child(v,root,"PS3_GAME",8,&v->game) || !(v->game.flags&2))
            return "ISO: PS3_GAME unavailable";
        return NULL;
    }
    return udf?"ISO: UDF without ISO 9660 unsupported":"ISO: no ISO 9660 primary volume";
}
static inline int iso_lookup(IsoVolume *v,const char *name,IsoExtent *out) {
    IsoExtent e=v->game;
    for (unsigned depth=0;depth<16;depth++) {
        size_t n=strcspn(name,"/");
        if (!n || name[0]=='.' || !iso_child(v,e,name,n,&e)) return 0;
        if (!name[n]) {
            *out=e;
            return 1;
        }
        name+=n+1;
    }
    return 0;
}
static inline int iso_find(IsoVolume *v,const char *name,IsoExtent *out) {
    return iso_lookup(v,name,out) && !(out->flags&2);
}
static inline FILE *iso_open_member(const char *path,const char *name,IsoExtent *e) {
    FILE *f=fopen(path,"rb");
    if (!f) return NULL;
    IsoVolume v;
    if (!iso_mount(&v,f) && iso_find(&v,name,e) && iso_seek(f,e->start)) return f;
    fclose(f);
    return NULL;
}
