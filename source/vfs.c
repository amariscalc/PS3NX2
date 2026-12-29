// SPDX-License-Identifier: MIT
#include "vfs.h"
#include "iso9660.h"
#include <string.h>
#include <limits.h>
#include <sys/stat.h>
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
// CellFsStat is packed on four-byte boundaries. Ownership and timestamps
// are virtualized so no host account information reaches the guest.
static PpuStatus metadata(Ppu *cpu,uint64_t size,int directory) {
    uint64_t out=cpu->gpr[4];
    memset(cpu->memory+out,0,52);
    ppu_write32(cpu,out,directory?0040555:0100444);
    store64(cpu,out+36,size);
    store64(cpu,out+44,2048);
    cpu->gpr[3]=0;
    return PPU_OK;
}
PpuStatus vfs_call(Ppu *cpu,Vfs *fs) {
    uint64_t *g=cpu->gpr, arg=g[3];
    if ((g[11]==808 || g[11]==809) &&
        (!g[4] || (g[4]&3) || cpu->size<52 || g[4]>cpu->size-52)) return PPU_BAD_ADDRESS;
    if(g[11]==801 || g[11]==808) {
        if(arg>=cpu->size) return PPU_BAD_ADDRESS;
        if(g[11]==801) {
            if(cpu->size<4 || g[5]>cpu->size-4 || (g[5]&3)) return PPU_BAD_ADDRESS;
            if(g[4]!=0) {g[3]=E_ACCESS;return PPU_OK;}
        }
        size_t left=cpu->size-arg;
        const char *p=(const char*)cpu->memory+arg;
        char path[1024];
        if(!memchr(p,0,left<512?left:512) || !resolve(p,fs,path,sizeof path)) {
            g[3]=E_ACCESS; return PPU_OK;
        }
        int image=iso_name(fs->disc) && !strncmp(p,"/dev_bdvd/PS3_GAME/",19);
        if (g[11]==808) {
            if (image) {
                FILE *file=fopen(fs->disc,"rb");
                IsoVolume v;
                IsoExtent member;
                int found=file && !iso_mount(&v,file) && iso_lookup(&v,p+19,&member);
                if (file) fclose(file);
                if (found) return metadata(cpu,member.size,member.flags&2);
            } else {
                struct stat st;
                if (!stat(path,&st)) return metadata(cpu,st.st_size,S_ISDIR(st.st_mode));
            }
            g[3]=E_NOENT;return PPU_OK;
        }
        unsigned i=0;
        while(i<8 && fs->fd[i]) ++i;
        if(i==8) {g[3]=0x8001002cu;return PPU_OK;}
        IsoExtent e={0};
        FILE *f=image?iso_open_member(fs->disc,p+19,&e):fopen(path,"rb");
        fs->image[i]=image;
        fs->base[i]=e.start;
        fs->length[i]=e.size;
        if(!f) {g[3]=E_NOENT;return PPU_OK;}
        fs->fd[i]=f; fs->opens++;
        ppu_write32(cpu,g[5],i+3); g[3]=0; return PPU_OK;
    }
    if(arg<3 || arg>=11 || !fs->fd[arg-3]) {g[3]=E_BADF;return PPU_OK;}
    FILE *f=fs->fd[arg-3];
    if(g[11]==804) {
        fs->fd[arg-3]=NULL; g[3]=fclose(f)?E_IO:0; return PPU_OK;
    }
    unsigned slot=(unsigned)arg-3;
    if (g[11]==809) {
        if (fs->image[slot]) return metadata(cpu,fs->length[slot],0);
        long old=ftell(f);
        if (old<0 || fseek(f,0,SEEK_END)) {g[3]=E_IO;return PPU_OK;}
        long size=ftell(f);
        if (fseek(f,old,SEEK_SET) || size<0) {g[3]=E_IO;return PPU_OK;}
        return metadata(cpu,(uint64_t)size,0);
    }
    if(cpu->size<8 || g[6]>cpu->size-8 || (g[6]&3)) return PPU_BAD_ADDRESS;
    uint64_t available=UINT64_MAX;
    if (fs->image[slot]) {
        long at=ftell(f);
        uint64_t start=fs->base[slot],len=fs->length[slot];
        if (at<0 || (uint64_t)at<start || (uint64_t)at-start>len) {g[3]=E_IO;return PPU_OK;}
        uint64_t offset=(uint64_t)at-start;
        available=len-offset;
        if (g[11]==818) {
            int64_t delta=(int64_t)g[4];
            uint64_t from=g[5]==0?0:g[5]==1?offset:len;
            if (g[5]>2 || delta<-(int64_t)from || delta>(int64_t)(len-from) ||
                !iso_seek(f,start+from+delta)) {g[3]=E_INVAL;return PPU_OK;}
            store64(cpu,g[6],from+delta);
            g[3]=0;return PPU_OK;
        }
    }
    if(g[11]==802) {
        if(g[4]>cpu->size || g[5]>cpu->size-g[4]) return PPU_BAD_ADDRESS;
        if(g[5]>16*1024*1024u || fs->bytes>16*1024*1024u-g[5]) {g[3]=E_INVAL;return PPU_OK;}
        size_t count=(size_t)g[5];
        if (count>available) count=(size_t)available;
        size_t n=fread(cpu->memory+g[4],1,count,f);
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
