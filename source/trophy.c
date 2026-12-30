// SPDX-License-Identifier: GPL-2.0-only
// Archive and configuration layouts follow RPCS3's Loader/TRP and TROPUSR. The record is a format of this project.
#include "trophy.h"
#include <stdlib.h>
#include <string.h>
static uint64_t be(const uint8_t *p,unsigned n) { uint64_t v=0; while (n--) v=v<<8|*p++; return v; }
int trophy_files(const uint8_t *d,size_t size,TrophyFile *out,int most) {
    if (size<64 || be(d,4)!=0xdca24d00u) return -1;
    uint64_t count=be(d+16,4),step=be(d+20,4),total=be(d+8,8);
    if (total>size || step<64 || step>4096 || count>1024 || 64+count*step>size) return -1;
    int n=0;
    for (uint64_t i=0;i<count && n<most;i++) {
        const uint8_t *e=d+64+i*step;
        uint64_t at=be(e+32,8),length=be(e+40,8);
        if (at>size || length>size-at) return -1;
        memcpy(out[n].name,e,32); out[n].name[32]=0;
        out[n].offset=(size_t)at; out[n].size=(size_t)length; ++n;
    }
    return n;
}
// The configuration is a flat XML file: attributes on <trophy>, text in <name>, <detail> and the titles.
static const char *find(const char *p,const char *end,const char *what) {
    size_t n=strlen(what);
    for (;p+n<=end;p++) if (!memcmp(p,what,n)) return p;
    return NULL;
}
static void text(char *out,size_t room,const char *p,const char *end) {
    static const struct { const char *name; char c; } entity[]={{"&amp;",'&'},{"&lt;",'<'},{"&gt;",'>'},{"&quot;",'"'},{"&apos;",'\''}};
    size_t n=0;
    while (p<end && n+1<room) {
        char c=*p; size_t step=1;
        if (c=='&') for (unsigned i=0;i<5;i++) { size_t k=strlen(entity[i].name); if ((size_t)(end-p)>=k && !memcmp(p,entity[i].name,k)) { c=entity[i].c; step=k; } }
        out[n++]=c; p+=step;
    }
    while (p<end && n && ((unsigned char)*p&0xc0)==0x80) { // never half a character
        int lead=((unsigned char)out[--n]&0xc0)!=0x80;
        if (lead) break;
    }
    out[n]=0;
}
static int element(char *out,size_t room,const char *p,const char *end,const char *name) {
    char open[32]="<",shut[32]="</";
    strcat(open,name); strcat(open,">"); strcat(shut,name); strcat(shut,">");
    const char *a=find(p,end,open),*b=a?find(a,end,shut):NULL;
    if (!b) return 0;
    text(out,room,a+strlen(open),b);
    return 1;
}
static int attribute(char *out,size_t room,const char *p,const char *end,const char *name) {
    char key[16]=" ";
    strcat(key,name); strcat(key,"=\"");
    const char *a=find(p,end,key),*b;
    if (!a) return 0;
    a+=strlen(key);
    b=find(a,end,"\"");
    if (!b) return 0;
    text(out,room,a,b);
    return 1;
}
int trophy_parse(TrophySet *t,const char *p,size_t size) {
    const char *end=p+size;
    p=find(p,end,"<trophyconf");
    if (!p) return 0;
    t->count=0; t->title[0]=t->detail[0]=0;
    memset(t->item,0,sizeof t->item);
    element(t->title,sizeof t->title,p,end,"title-name");
    element(t->detail,sizeof t->detail,p,end,"title-detail");
    for (;(p=find(p,end,"<trophy "));) {
        const char *head=find(p,end,">"),*tail;
        char v[16];
        if (!head) return 0;
        tail=head[-1]=='/'?head:find(head,end,"</trophy>");
        if (!tail || !attribute(v,sizeof v,p,head,"id")) return 0;
        char *rest;
        unsigned long id=strtoul(v,&rest,10);
        if (rest==v || id>=TROPHIES || t->item[id].present) return 0;
        Trophy *q=t->item+id;
        q->present=1; q->platinum=-1;
        if (attribute(v,sizeof v,p,head,"ttype")) q->grade=v[0]=='P'?TROPHY_PLATINUM:v[0]=='G'?TROPHY_GOLD:v[0]=='S'?TROPHY_SILVER:v[0]=='B'?TROPHY_BRONZE:0;
        q->hidden=attribute(v,sizeof v,p,head,"hidden") && v[0]=='y';
        if (attribute(v,sizeof v,p,head,"pid")) q->platinum=atoi(v);
        element(q->name,sizeof q->name,head,tail,"name");
        element(q->detail,sizeof q->detail,head,tail,"detail");
        ++t->count;
        p=tail;
    }
    for (unsigned i=0;i<TROPHIES;i++) if (t->item[i].present!=(i<t->count)) return 0; // identifiers run from zero without gaps
    return 1;
}
void trophy_save(const TrophySet *t,uint8_t r[TROPHY_RECORD]) {
    memset(r,0,TROPHY_RECORD); memcpy(r,"PS3NX2TR",8); r[11]=1; r[15]=(uint8_t)t->count;
    for (unsigned i=0;i<TROPHIES;i++) for (unsigned k=0;k<8;k++) r[16+8*i+k]=(uint8_t)(t->unlocked[i]>>(56-8*k));
}
int trophy_load(TrophySet *t,const uint8_t *r,size_t size) {
    if (size!=TROPHY_RECORD || memcmp(r,"PS3NX2TR",8) || be(r+8,4)!=1) return 0;
    for (unsigned i=0;i<TROPHIES;i++) t->unlocked[i]=i<t->count?be(r+16+8*i,8):0;
    return 1;
}
int trophy_platinum(const TrophySet *t,unsigned id) {
    if (id>=t->count) return -1;
    int p=t->item[id].platinum;
    if (p<0 || (unsigned)p>=t->count || t->item[p].grade!=TROPHY_PLATINUM || t->unlocked[p]) return -1;
    for (unsigned i=0;i<t->count;i++) if (t->item[i].platinum==p && !t->unlocked[i]) return -1;
    return p;
}
