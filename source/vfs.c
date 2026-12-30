// SPDX-License-Identifier: MIT
#include "vfs.h"
#include "iso9660.h"
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#define ROOT "sdmc:/switch/PS3NX2/"
#define E_NOENT 0x80010006u
#define E_BADF 0x8001002au
#define E_INVAL 0x80010002u
#define E_ACCESS 0x80010029u
#define E_IO 0x8001002bu
#define E_MFILE 0x8001002cu
typedef struct VfsDir { unsigned count,next; struct { uint8_t type; char name[256]; } item[]; } VfsDir;
enum { DIR_ITEMS=4096 };

// Maps a guest path to a host path, or to a member of the disc image.
// Returns 0 when rejected, 1 for a host path, 2 for an image member, 3 for a writable host path.
static int resolve(const char *p,const Vfs *fs,char *out,size_t cap) {
    static const struct { const char *guest,*host; } mounts[]={
        {"/dev_hdd0","dev_hdd0"},{"/dev_usb000","dev_usb000"},{"/dev_flash","dev_flash"},
        {"/dev_bdvd/PS3_GAME",NULL},{"/app_home","USRDIR"}};
    char clean[1024];
    size_t n=0;
    for (const char *q=p;*q;q++) { // collapse repeated separators
        if (*q=='/' && n && clean[n-1]=='/') continue;
        if (n+1>=sizeof clean) return 0;
        clean[n++]=*q;
    }
    if (n>1 && clean[n-1]=='/') --n;
    clean[n]=0;
    for (unsigned i=0;i<sizeof mounts/sizeof *mounts;i++) {
        size_t k=strlen(mounts[i].guest);
        if (strncmp(clean,mounts[i].guest,k) || (clean[k] && clean[k]!='/')) continue;
        const char *rest=clean+k+(clean[k]=='/');
        for (const char *q=rest;*q;) {
            size_t len=strcspn(q,"/");
            if (!len || q[len-1]=='.' || q[len-1]==' ') return 0;
            for (size_t j=0;j<len;++j)
                if ((unsigned char)q[j]<32 || q[j]==':' || q[j]=='\\') return 0;
            q+=len+(q[len]=='/');
        }
        const char *root=fs->root?fs->root:ROOT,*sub=mounts[i].host?mounts[i].host:"";
        char base[600];
        if (i>=3) root=fs->disc;
        else { size_t r=strlen(root); if (r>=sizeof base) return 0; memcpy(base,root,r+1); while (r && base[r-1]=='/') base[--r]=0; root=base; }
        if (!root || !*root) return 0;
        int image=i>=3 && iso_name(fs->disc);
        int w=image?snprintf(out,cap,"%s%s%s",sub,*sub && *rest?"/":"",rest):
                    snprintf(out,cap,"%s%s%s%s%s",root,*sub?"/":"",sub,*rest?"/":"",rest);
        if (w<0 || (size_t)w>=cap) return 0;
        return image?2:i<2?3:1;
    }
    return 0;
}
int vfs_load(Vfs *fs,const char *guest,uint8_t **data,size_t *size) {
    char path[1024];
    int kind=resolve(guest,fs,path,sizeof path);
    IsoExtent e={0};
    FILE *f=!kind?NULL:kind==2?iso_open_member(fs->disc,path,&e):fopen(path,"rb");
    if (!f) return 0;
    long n=-1;
    if (kind==2) n=(long)e.size;
    else if (!fseek(f,0,SEEK_END)) { n=ftell(f); if (fseek(f,0,SEEK_SET)) n=-1; }
    uint8_t *p=n>0 && n<=64*1024*1024?malloc((size_t)n):NULL;
    int ok=p && fread(p,1,(size_t)n,f)==(size_t)n;
    fclose(f);
    if (!ok) { free(p); return 0; }
    *data=p;
    *size=(size_t)n;
    return 1;
}
static int add_item(VfsDir **d,const char *name,size_t n,int directory) {
    VfsDir *x=*d;
    if (n>255 || x->count==DIR_ITEMS) return 1;
    if (!(x->count&(x->count-1))) {
        x=realloc(x,sizeof *x+(x->count?2*(size_t)x->count:1)*sizeof *x->item);
        if (!x) return 0;
        *d=x;
    }
    x->item[x->count].type=directory?1:2;
    memset(x->item[x->count].name,0,256);
    memcpy(x->item[x->count++].name,name,n);
    return 1;
}
static VfsDir *list_directory(const Vfs *fs,const char *path,int image) {
    VfsDir *d=calloc(1,sizeof *d);
    int ok=d!=NULL;
    if (ok && image) {
        IsoVolume v;
        IsoExtent e;
        FILE *f=fopen(fs->disc,"rb");
        ok=f && !iso_mount(&v,f);
        if (ok) { if (*path) ok=iso_lookup(&v,path,&e) && (e.flags&2); else e=v.game; }
        uint8_t sector[2048];
        for (uint64_t off=0;ok && off<e.size;off+=2048) {
            size_t len=e.size-off<2048?(size_t)(e.size-off):2048;
            ok=iso_fetch(&v,e.start+off,sector,len);
            for (size_t i=0;ok && i<len && sector[i];i+=sector[i]) {
                const uint8_t *p=sector+i;
                if (p[0]>len-i || p[0]<34 || p[32]>p[0]-33) { ok=0; break; }
                size_t n=p[32];
                const char *name=(const char*)p+33;
                if (n==1 && (unsigned char)*name<2) { ok=add_item(&d,*name?"..":".",*name?2:1,1); continue; }
                if (n>=2 && name[n-2]==';') n-=2;
                if (n && name[n-1]=='.') --n;
                ok=add_item(&d,name,n,p[25]&2);
            }
        }
        if (f) fclose(f);
    } else if (ok) {
        DIR *h=opendir(path);
        ok=h!=NULL;
        struct dirent *e;
        while (ok && (e=readdir(h))) {
            char full[1300];
            struct stat st;
            int n=snprintf(full,sizeof full,"%s/%s",path,e->d_name);
            if (n<0 || (size_t)n>=sizeof full || stat(full,&st)) continue;
            ok=add_item(&d,e->d_name,strlen(e->d_name),S_ISDIR(st.st_mode));
        }
        if (h) closedir(h);
    }
    if (!ok) { free(d); return NULL; }
    return d;
}
static void store64(Ppu *cpu,uint64_t p,uint64_t value) {
    ppu_write32(cpu,p,(uint32_t)(value>>32));
    ppu_write32(cpu,p+4,(uint32_t)value);
}
void vfs_close(Vfs *fs) {
    for(unsigned i=0;i<VFS_FILES;i++) if(fs->fd[i]) {
        fclose(fs->fd[i]); fs->fd[i]=NULL;
    }
    for(unsigned i=0;i<VFS_DIRS;i++) { free(fs->dir[i]); fs->dir[i]=NULL; }
}
// CellFsStat is packed on four-byte boundaries. Ownership and timestamps
// are virtualized so no host account information reaches the guest.
static PpuStatus metadata(Ppu *cpu,uint64_t size,int directory) {
    uint64_t out=cpu->gpr[4];
    memset(ppu_at(cpu,out,52),0,52);
    ppu_dirty(cpu,out,52);
    ppu_write32(cpu,out,directory?0040555:0100444);
    store64(cpu,out+36,size);
    store64(cpu,out+44,2048);
    cpu->gpr[3]=0;
    return PPU_OK;
}
// CELL_FS_O_CREAT 0100, EXCL 0200, TRUNC 01000, APPEND 02000 (octal).
static FILE *open_storage(const char *path,unsigned flags) {
    FILE *f=fopen(path,"rb");
    int exists=f!=NULL;
    if (f) fclose(f);
    errno=0;
    if (exists && flags&0100 && flags&0200) { errno=EEXIST; return NULL; }
    if (!exists && !(flags&0100)) return NULL;
    if (flags&02000) return fopen(path,"a+b");
    return fopen(path,!exists || flags&01000?"w+b":"r+b");
}
static int valid(const Ppu *c,uint64_t a,size_t n) { return a && !(a&3) && ppu_at(c,a,n); }
PpuStatus vfs_call(Ppu *cpu,Vfs *fs) {
    uint64_t *g=cpu->gpr, arg=g[3];
    unsigned sc=(unsigned)g[11];
    if ((sc==808 || sc==809) && !valid(cpu,g[4],52)) return PPU_BAD_ADDRESS;
    if (sc==801 || sc==805 || sc==808) {
        if (sc!=808 && !valid(cpu,g[sc==801?5:4],4)) return PPU_BAD_ADDRESS;
        const char *p=NULL;
        for (size_t n=1;n<=1024;n++) {
            const uint8_t *at=ppu_at(cpu,arg,n);
            if (!at) return PPU_BAD_ADDRESS;
            if (!at[n-1]) { p=(const char*)at; break; }
        }
        char path[1024];
        int kind=p?resolve(p,fs,path,sizeof path):0;
        unsigned flags=sc==801?(unsigned)g[4]:0;
        if (!kind || (flags&~03303u)!=0 || (flags&3)==3 || (flags && kind!=3)) { g[3]=E_ACCESS; return PPU_OK; } // only storage is writable
        int image=kind==2;
        if (sc==808) {
            if (image) {
                FILE *file=fopen(fs->disc,"rb");
                IsoVolume v;
                IsoExtent member={0};
                int found=file && !iso_mount(&v,file);
                if (found && *path) found=iso_lookup(&v,path,&member);
                else member=v.game;
                if (file) fclose(file);
                if (found) return metadata(cpu,member.size,member.flags&2);
            } else {
                struct stat st;
                if (!stat(path,&st)) return metadata(cpu,(uint64_t)st.st_size,S_ISDIR(st.st_mode));
            }
            g[3]=E_NOENT;return PPU_OK;
        }
        if (sc==805) {
            unsigned i=0;
            while (i<VFS_DIRS && fs->dir[i]) ++i;
            if (i==VFS_DIRS) { g[3]=E_MFILE; return PPU_OK; }
            fs->dir[i]=list_directory(fs,path,image);
            if (!fs->dir[i]) { g[3]=E_NOENT; return PPU_OK; }
            ppu_write32(cpu,g[4],3+VFS_FILES+i);
            g[3]=0; return PPU_OK;
        }
        unsigned i=0;
        while(i<VFS_FILES && fs->fd[i]) ++i;
        if(i==VFS_FILES) {g[3]=E_MFILE;return PPU_OK;}
        IsoExtent e={0};
        FILE *f=image?iso_open_member(fs->disc,path,&e):flags?open_storage(path,flags):fopen(path,"rb");
        if (!f && flags && errno==EEXIST) { g[3]=0x80010014u; return PPU_OK; }
        fs->image[i]=(unsigned)image;
        fs->base[i]=e.start;
        fs->length[i]=e.size;
        if(!f) {g[3]=E_NOENT;return PPU_OK;}
        fs->fd[i]=f; fs->opens++;
        ppu_write32(cpu,g[5],i+3); g[3]=0; return PPU_OK;
    }
    if ((sc>=811 && sc<=814) || sc==831) { // mkdir, rename, rmdir, unlink, truncate
        char from[1024],to[1024];
        const char *names[2]={0};
        for (unsigned k=0;k<(sc==812?2u:1u);k++) for (size_t n=1;n<=1024;n++) {
            const uint8_t *at=ppu_at(cpu,g[3+k],n);
            if (!at) return PPU_BAD_ADDRESS;
            if (!at[n-1]) { names[k]=(const char*)at; break; }
        }
        if (!names[0] || resolve(names[0],fs,from,sizeof from)!=3 || (sc==812 && (!names[1] || resolve(names[1],fs,to,sizeof to)!=3))) { g[3]=E_ACCESS; return PPU_OK; }
        int rc=sc==811?mkdir(from,0777):sc==812?rename(from,to):sc==813?rmdir(from):sc==814?unlink(from):truncate(from,(off_t)g[4]);
        g[3]=!rc?0:errno==ENOENT?E_NOENT:errno==EEXIST?0x80010014u:errno==ENOTEMPTY?0x80010036u:E_IO;
        return PPU_OK;
    }
    if (sc==806 || sc==807) {
        uint64_t i=arg-3-VFS_FILES;
        if (i>=VFS_DIRS || !fs->dir[i]) {g[3]=E_BADF;return PPU_OK;}
        VfsDir *d=fs->dir[i];
        if (sc==807) { free(d); fs->dir[i]=NULL; g[3]=0; return PPU_OK; }
        uint8_t *out=ppu_at(cpu,g[4],258);
        if (!g[4] || !out || !valid(cpu,g[5],8)) return PPU_BAD_ADDRESS;
        memset(out,0,258);
        int more=d->next<d->count;
        if (more) {
            out[0]=d->item[d->next].type;
            out[1]=(uint8_t)strlen(d->item[d->next].name);
            memcpy(out+2,d->item[d->next++].name,256);
        }
        ppu_dirty(cpu,g[4],258);
        store64(cpu,g[5],more?258:0);
        g[3]=0; return PPU_OK;
    }
    if(arg<3 || arg>=3+VFS_FILES || !fs->fd[arg-3]) {g[3]=E_BADF;return PPU_OK;}
    FILE *f=fs->fd[arg-3];
    if(sc==804) {
        fs->fd[arg-3]=NULL; g[3]=fclose(f)?E_IO:0; return PPU_OK;
    }
    unsigned slot=(unsigned)arg-3;
    if (sc==809) {
        if (fs->image[slot]) return metadata(cpu,fs->length[slot],0);
        long old=ftell(f);
        if (old<0 || fseek(f,0,SEEK_END)) {g[3]=E_IO;return PPU_OK;}
        long size=ftell(f);
        if (fseek(f,old,SEEK_SET) || size<0) {g[3]=E_IO;return PPU_OK;}
        return metadata(cpu,(uint64_t)size,0);
    }
    if (sc==820) { g[3]=fflush(f)?E_IO:0; return PPU_OK; }
    if (sc==832) { g[3]=fflush(f) || ftruncate(fileno(f),(off_t)g[4])?E_IO:0; return PPU_OK; }
    if(!valid(cpu,g[6],8)) return PPU_BAD_ADDRESS;
    if (sc==803) {
        size_t count=(size_t)(g[5]&UINT32_MAX);
        const uint8_t *from=ppu_at(cpu,g[4],count);
        if (count && !from) return PPU_BAD_ADDRESS;
        if (!fs->unbounded && count>16*1024*1024u) { g[3]=E_INVAL; return PPU_OK; }
        fseek(f,0,SEEK_CUR); // switching between reading and writing needs a seek
        size_t n=count?fwrite(from,1,count,f):0;
        store64(cpu,g[6],n);
        g[3]=n==count?0:E_IO;
        if (ferror(f)) clearerr(f);
        return PPU_OK;
    }
    uint64_t available=UINT64_MAX;
    if (fs->image[slot]) {
        long at=ftell(f);
        uint64_t start=fs->base[slot],len=fs->length[slot];
        if (at<0 || (uint64_t)at<start || (uint64_t)at-start>len) {g[3]=E_IO;return PPU_OK;}
        uint64_t offset=(uint64_t)at-start;
        available=len-offset;
        if (sc==818) {
            int64_t delta=(int64_t)g[4];
            uint64_t from=g[5]==0?0:g[5]==1?offset:len;
            if (g[5]>2 || delta<-(int64_t)from || delta>(int64_t)(len-from) ||
                !iso_seek(f,start+from+(uint64_t)delta)) {g[3]=E_INVAL;return PPU_OK;}
            store64(cpu,g[6],from+(uint64_t)delta);
            g[3]=0;return PPU_OK;
        }
    }
    if(sc==802) {
        size_t count=(size_t)(g[5]&UINT32_MAX);
        if(!fs->unbounded && (count>16*1024*1024u || fs->bytes>16*1024*1024u-count)) {g[3]=E_INVAL;return PPU_OK;}
        if (count>available) count=(size_t)available;
        // Only the bytes that exist need a mapped destination.
        uint8_t *to=ppu_at(cpu,g[4],count);
        if (count && !to) return PPU_BAD_ADDRESS;
        if (!fs->image[slot]) fseek(f,0,SEEK_CUR);
        size_t n=count?fread(to,1,count,f):0;
        ppu_dirty(cpu,g[4],n);
        fs->bytes+=(unsigned)n;
        store64(cpu,g[6],n); g[3]=ferror(f)?E_IO:0; return PPU_OK;
    }
    if(sc!=818) return PPU_UNSUPPORTED;
    int64_t delta=(int64_t)g[4];
    if(g[5]>2 || delta>INT_MAX || delta<INT_MIN ||
       fseek(f,(long)delta,g[5]==0?SEEK_SET:g[5]==1?SEEK_CUR:SEEK_END)) {
        g[3]=E_INVAL;return PPU_OK;
    }
    long pos=ftell(f);
    if(pos<0) {g[3]=E_IO;return PPU_OK;}
    store64(cpu,g[6],(uint64_t)pos); g[3]=0; return PPU_OK;
}
uint32_t vfs_at(Ppu *cpu,Vfs *fs,uint64_t fd,uint64_t offset,uint64_t buffer,uint64_t size,int write,uint64_t *done) {
    *done=0;
    if (fd<3 || fd>=3+VFS_FILES || !fs->fd[fd-3]) return E_BADF;
    FILE *f=fs->fd[fd-3];
    int image=(int)fs->image[fd-3];
    if (write && image) return E_BADF;
    if (offset>INT64_MAX || (size>16*1024*1024u && !fs->unbounded)) return E_INVAL;
    if (image) { uint64_t n=fs->length[fd-3]; if (offset>=n) return 0; if (size>n-offset) size=n-offset; }
    uint8_t *p=size?ppu_at(cpu,buffer,(size_t)size):NULL;
    if (size && !p) return 1;
    off_t old=ftello(f);
    if (old<0 || fseeko(f,(off_t)(offset+(image?fs->base[fd-3]:0)),SEEK_SET)) return E_IO;
    size_t n=!size?0:write?fwrite(p,1,(size_t)size,f):fread(p,1,(size_t)size,f);
    int bad=ferror(f);
    clearerr(f);
    if (fseeko(f,old,SEEK_SET)) bad=1;
    if (!write) { ppu_dirty(cpu,buffer,n); fs->bytes+=(unsigned)n; }
    *done=n;
    // A file opened for the other direction only refuses the transfer
    return bad?(n?E_IO:E_BADF):0;
}
PpuStatus vfs_space(Ppu *cpu,Vfs *fs,int block) {
    uint64_t *g=cpu->gpr;
    (void)fs;
    if (!valid(cpu,g[4],block?8:4) || !valid(cpu,g[5],8)) return PPU_BAD_ADDRESS;
    if (block) { store64(cpu,g[4],2048); store64(cpu,g[5],4096); }
    else { ppu_write32(cpu,g[4],4096); store64(cpu,g[5],262144); } // 1 GiB
    g[3]=0;
    return PPU_OK;
}
// ---- Host side access for library modules
FILE *vfs_host_open(Vfs *fs,const char *guest,const char *mode) {
    char path[1200];
    int kind=resolve(guest,fs,path,sizeof path);
    if (!kind || kind==2 || (kind!=3 && strcmp(mode,"rb"))) return NULL;
    return fopen(path,mode);
}
int vfs_host_folder(Vfs *fs,const char *guest) { // creates every missing level below the mount
    char path[1200],part[1200];
    if (resolve(guest,fs,path,sizeof path)!=3) return 0;
    for (size_t i=1;path[i];i++) if (path[i]=='/') { memcpy(part,path,i); part[i]=0; mkdir(part,0777); }
    mkdir(path,0777);
    struct stat st;
    return !stat(path,&st) && S_ISDIR(st.st_mode);
}
int vfs_host_list(Vfs *fs,const char *guest,VfsItem *out,int most,int64_t times[3]) { // -1 without that folder
    char path[1200];
    struct stat st;
    if (resolve(guest,fs,path,sizeof path)!=3 || stat(path,&st) || !S_ISDIR(st.st_mode)) return -1;
    times[0]=st.st_atime; times[1]=st.st_mtime; times[2]=st.st_ctime;
    DIR *h=opendir(path);
    if (!h) return -1;
    int n=0;
    for (struct dirent *e;n<most && (e=readdir(h));) {
        char full[1500];
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..") || strlen(e->d_name)>=sizeof out->name) continue;
        snprintf(full,sizeof full,"%s/%s",path,e->d_name);
        if (stat(full,&st)) continue;
        snprintf(out[n].name,sizeof out[n].name,"%s",e->d_name);
        out[n].size=S_ISDIR(st.st_mode)?0:(uint64_t)st.st_size; out[n].time=st.st_mtime; out[n++].directory=S_ISDIR(st.st_mode);
    }
    closedir(h);
    return n;
}
int vfs_host_remove(Vfs *fs,const char *folder,const char *name) {
    char guest[600],path[1200];
    snprintf(guest,sizeof guest,"%s/%s",folder,name);
    return resolve(guest,fs,path,sizeof path)==3 && !remove(path);
}
uint64_t vfs_host_free(Vfs *fs) {
    char path[1200];
    struct statvfs v;
    if (resolve("/dev_hdd0",fs,path,sizeof path)!=3 || statvfs(path,&v)) return UINT64_C(1)<<30;
    return (uint64_t)v.f_bavail*v.f_frsize;
}
