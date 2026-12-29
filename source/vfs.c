// SPDX-License-Identifier: MIT
#include "vfs.h"
#include <string.h>
#include <limits.h>
#define ROOT "sdmc:/switch/PS3NX2/"
#define E_NOENT 0x80010006u
#define E_BADF 0x8001002au
#define E_INVAL 0x80010002u
#define E_ACCESS 0x80010029u
#define E_IO 0x8001002bu
static int resolve(const char *p,const Vfs *fs,char *out,size_t cap) {
    const char *root=NULL;
    if (!strncmp(p,"/dev_hdd0/",10)) {root=ROOT "dev_hdd0";p+=10;}
    else if (!strncmp(p,"/dev_usb000/",12)) {root=ROOT "dev_usb000";p+=12;}
    else if (!strncmp(p,"/dev_bdvd/PS3_GAME/",19)) {root=fs->disc;p+=19;}
    if (!root || !*root || !*p) return 0;
    for (const char *q=p;;) {
        size_t n=strcspn(q,"/");
        if (!n || q[n-1]=='.' || q[n-1]==' ') return 0;
        for (size_t i=0;i<n;++i)
            if ((unsigned char)q[i]<32 || q[i]==':' || q[i]=='\\') return 0;
        q+=n;
        if (!*q) break;
        q++;
    }
    int n=snprintf(out,cap,"%s/%s",root,p);
    return n>0 && (size_t)n<cap;
}
static void store64(Ppu *cpu,uint64_t p,uint64_t value) {
    ppu_write32(cpu,p,(uint32_t)(value>>32));
    ppu_write32(cpu,p+4,(uint32_t)value);
}
void vfs_close(Vfs *fs) {
    for(unsigned i=0;i<8;i++) if(fs->fd[i]) {
        fclose(fs->fd[i]); fs->fd[i]=NULL;
    }
}
PpuStatus vfs_call(Ppu *cpu,Vfs *fs) {
    uint64_t *g=cpu->gpr, arg=g[3];
    if(g[11]==801) {
        if(arg>=cpu->size || g[5]>cpu->size-4 || (g[5]&3)) return PPU_BAD_ADDRESS;
        if(g[4]!=0) {g[3]=E_ACCESS;return PPU_OK;}
        size_t left=cpu->size-arg;
        const char *p=(const char*)cpu->memory+arg;
        char path[1024];
        if(!memchr(p,0,left<512?left:512) || !resolve(p,fs,path,sizeof path)) {
            g[3]=E_ACCESS; return PPU_OK;
        }
        unsigned i=0;
        while(i<8 && fs->fd[i]) ++i;
        if(i==8) {g[3]=0x8001002cu;return PPU_OK;}
        FILE *f=fopen(path,"rb");
        if(!f) {g[3]=E_NOENT;return PPU_OK;}
        fs->fd[i]=f; fs->opens++;
        ppu_write32(cpu,g[5],i+3); g[3]=0; return PPU_OK;
    }
    if(arg<3 || arg>=11 || !fs->fd[arg-3]) {g[3]=E_BADF;return PPU_OK;}
    FILE *f=fs->fd[arg-3];
    if(g[11]==804) {
        fs->fd[arg-3]=NULL; g[3]=fclose(f)?E_IO:0; return PPU_OK;
    }
    if(g[6]>cpu->size-8 || (g[6]&3)) return PPU_BAD_ADDRESS;
    if(g[11]==802) {
        if(g[4]>cpu->size || g[5]>cpu->size-g[4]) return PPU_BAD_ADDRESS;
        if(g[5]>16*1024*1024u || fs->bytes>16*1024*1024u-g[5]) {g[3]=E_INVAL;return PPU_OK;}
        size_t n=fread(cpu->memory+g[4],1,(size_t)g[5],f);
        fs->bytes+=(unsigned)n;
        store64(cpu,g[6],n); g[3]=ferror(f)?E_IO:0; return PPU_OK;
    }
    if(g[11]!=818) return PPU_UNSUPPORTED;
    int64_t delta=(int64_t)g[4];
    if(g[5]>2 || delta>INT_MAX || delta<INT_MIN ||
       fseek(f,(long)delta,g[5]==0?SEEK_SET:g[5]==1?SEEK_CUR:SEEK_END)) {
        g[3]=E_INVAL;return PPU_OK;
    }
    long pos=ftell(f);
    if(pos<0) {g[3]=E_IO;return PPU_OK;}
    store64(cpu,g[6],(uint64_t)pos); g[3]=0; return PPU_OK;
}
