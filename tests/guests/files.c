// SPDX-License-Identifier: MIT
// FILESYSTEM: files and folders, PNG and JPEG pictures, and cellSync between threads.
#include "guest.h"
extern const u8 picture_png[],picture_jpg[]; extern const u32 picture_png_size,picture_jpg_size;
extern s32 cellFsOpen(const char *,s32,s32 *,const void *,u64),cellFsClose(s32),cellFsRead(s32,void *,u64,u64 *),cellFsWrite(s32,const void *,u64,u64 *),cellFsLseek(s32,long,s32,u64 *);
extern s32 cellFsMkdir(const char *,s32),cellFsRmdir(const char *),cellFsUnlink(const char *),cellFsRename(const char *,const char *),cellFsOpendir(const char *,s32 *),cellFsReaddir(s32,void *,u64 *),cellFsClosedir(s32);
extern s32 cellPngDecCreate(u32 *,const void *,void *),cellPngDecOpen(u32,u32 *,const void *,void *),cellPngDecReadHeader(u32,u32,void *),cellPngDecSetParameter(u32,u32,const void *,void *),cellPngDecDecodeData(u32,u32,void *,const void *,void *),cellPngDecClose(u32,u32),cellPngDecDestroy(u32);
extern s32 cellJpgDecCreate(u32 *,const void *,void *),cellJpgDecOpen(u32,u32 *,const void *,void *),cellJpgDecReadHeader(u32,u32,void *),cellJpgDecSetParameter(u32,u32,const void *,void *),cellJpgDecDecodeData(u32,u32,void *,const void *,void *),cellJpgDecClose(u32,u32),cellJpgDecDestroy(u32);
extern s32 cellSyncMutexInitialize(void *),cellSyncMutexLock(void *),cellSyncMutexUnlock(void *),cellSyncBarrierInitialize(void *,u16),cellSyncBarrierNotify(void *),cellSyncBarrierWait(void *);
extern s32 cellSyncQueueInitialize(void *,void *,u32,u32),cellSyncQueuePush(void *,const void *),cellSyncQueuePop(void *,void *),cellSyncQueueTryPop(void *,void *),cellSyncQueueSize(void *);
static u8 pixels[64*48*4] ALIGN(16),block[5000] ALIGN(16),back[5000] ALIGN(16);
static u32 mutex ALIGN(4),barrier ALIGN(4),queue[8] ALIGN(32),counter; static u8 ring[8*16] ALIGN(16);
enum { THREADS=3, ROUNDS=200, ITEMS=300 };
static void worker(u64 index) {
    for (u32 i=0;i<ROUNDS;i++) { cellSyncMutexLock(&mutex); u32 v=counter; if (i%16==0) lv2(43,0,0,0,0,0,0); counter=v+1; cellSyncMutexUnlock(&mutex); }
    for (u32 i=0;i<ITEMS;i++) { u32 item[4] ALIGN(16)={(u32)index,i,index*1000+i,7}; cellSyncQueuePush(queue,item); }
    cellSyncBarrierNotify(&barrier);
    sys_ppu_thread_exit(0);
}
// Asynchronous transfers: the title's function runs on another thread once each is done
extern s32 cellFsReadWithOffset(s32,u64,void *,u64,u64 *),cellFsWriteWithOffset(s32,u64,const void *,u64,u64 *),cellFsAioInit(const char *),cellFsAioFinish(const char *),cellFsAioRead(void *,s32 *,const void *),cellFsAioWrite(void *,s32 *,const void *);
typedef struct { u32 fd,rest; u64 offset; u32 buffer,pad; u64 size,user; } Transfer;
static Transfer job[4]; static volatile u32 finished; static s32 told[4],failure[4]; static u64 moved[4];
static void transferred(Transfer *t,s32 error,s32 id,u64 size) { u32 i=(u32)t->user; told[i]=id; failure[i]=error; moved[i]=size; ++finished; }
static int transfers(s32 fd) {
    u32 opd[2]; s32 id[4]; u64 n,at;
    descriptor(opd,(void*)transferred);
    CHECK(!cellFsLseek(fd,77,0,&at) && !cellFsReadWithOffset(fd,4500,back,100,&n) && n==100 && back[0]==block[4500] && back[99]==block[4599]);
    CHECK(!cellFsWriteWithOffset(fd,4700,"middle",6,&n) && n==6 && !cellFsLseek(fd,0,1,&at) && at==77);
    CHECK((u32)cellFsAioRead(job,id,opd)==0x8001002fu && !cellFsAioInit("/dev_hdd0"));
    for (u32 i=0;i<4;i++) job[i]=(Transfer){i==3?200u:(u32)fd,0,i==1?4700:i*1000,EA(back+i*1000),0,i==1?6:900,i};
    for (u32 i=0;i<4;i++) CHECK(!(i==2?cellFsAioWrite(job+i,id+i,opd):cellFsAioRead(job+i,id+i,opd)));
    for (u32 i=0;i<2000 && finished<4;i++) lv2(141,100,0,0,0,0,0);
    CHECK(finished==4 && !cellFsAioFinish("/dev_hdd0"));
    for (u32 i=0;i<4;i++) CHECK(told[i]==id[i] && (i==3?(u32)failure[i]==0x8001002au && !moved[i]:!failure[i] && moved[i]==(i==1?6:900)));
    for (u32 i=0;i<900;i++) CHECK(back[i]==block[i]);
    CHECK(back[1000]=='m' && back[1005]=='e');
    return 0;
}
int main(void) {
    // Files
    const char *dir="/dev_hdd0/game/PS3NX2FS";
    s32 fd; u64 n;
    cellFsMkdir("/dev_hdd0/game",0777); cellFsMkdir(dir,0777);
    cellFsUnlink("/dev_hdd0/game/PS3NX2FS/B.BIN");
    for (u32 i=0;i<sizeof block;i++) block[i]=(u8)(i*17+(i>>7));
    CHECK(!cellFsOpen("/dev_hdd0/game/PS3NX2FS/A.BIN",0100|01000|1,&fd,0,0));
    for (u32 i=0;i<sizeof block;i+=1000) CHECK(!cellFsWrite(fd,block+i,1000,&n) && n==1000);
    CHECK(!cellFsClose(fd) && !cellFsRename("/dev_hdd0/game/PS3NX2FS/A.BIN","/dev_hdd0/game/PS3NX2FS/B.BIN"));
    CHECK(cellFsOpen("/dev_hdd0/game/PS3NX2FS/A.BIN",0,&fd,0,0) && !cellFsOpen("/dev_hdd0/game/PS3NX2FS/B.BIN",0,&fd,0,0));
    CHECK(!cellFsLseek(fd,1234,0,&n) && n==1234 && !cellFsRead(fd,back,sizeof back,&n) && n==sizeof block-1234 && !cellFsClose(fd));
    for (u32 i=0;i<n;i++) CHECK(back[i]==block[1234+i]);
    CHECK(!cellFsOpen("/dev_hdd0/game/PS3NX2FS/B.BIN",02,&fd,0,0)); { int rc=transfers(fd); if (rc) return rc; } CHECK(!cellFsClose(fd));
    u32 files=0; struct { u8 type,length; char name[256]; } entry;
    CHECK(!cellFsOpendir(dir,&fd));
    while (!cellFsReaddir(fd,&entry,&n) && n) files+=entry.type==2;
    CHECK(files==1 && !cellFsClosedir(fd) && cellFsRmdir(dir) && !cellFsUnlink("/dev_hdd0/game/PS3NX2FS/B.BIN") && !cellFsRmdir(dir));
    // Pictures: 64x48, red grows to the right, green downwards
    u32 decoder,stream,version,info[8],in[8]={0},open; u64 out[6],line,done[2];
    struct { u32 select,name; u64 offset; u32 size,memory,bytes,spu; } source={1,0,0,0,EA(picture_png),picture_png_size,0};
    CHECK(!cellPngDecCreate(&decoder,info,&version) && !cellPngDecOpen(decoder,&stream,&source,&open) && !cellPngDecReadHeader(decoder,stream,info));
    CHECK(info[0]==64 && info[1]==48 && info[2]==4 && info[3]==10 && info[4]==8);
    in[2]=20; in[3]=8; in[4]=1; line=64*4;
    CHECK(!cellPngDecSetParameter(decoder,stream,in,out) && out[0]==256 && !cellPngDecDecodeData(decoder,stream,pixels,&line,done));
    for (u32 y=0;y<48;y++) for (u32 x=0;x<64;x++) { const u8 *p=pixels+4*(64*y+x); CHECK(p[0]==255-x && p[1]==x*4 && p[2]==y*5 && p[3]==128); }
    CHECK(!cellPngDecClose(decoder,stream) && !cellPngDecDestroy(decoder));
    source.memory=EA(picture_jpg); source.bytes=picture_jpg_size;
    CHECK(!cellJpgDecCreate(&decoder,info,&version) && !cellJpgDecOpen(decoder,&stream,&source,&open) && !cellJpgDecReadHeader(decoder,stream,info) && info[0]==64 && info[1]==48);
    in[0]=0; in[1]=1; in[2]=0; in[3]=1; in[4]=10; in[5]=0xff000000; // bottom to top
    CHECK(!cellJpgDecSetParameter(decoder,stream,in,out) && !cellJpgDecDecodeData(decoder,stream,pixels,&line,done));
    for (u32 y=0;y<48;y++) for (u32 x=0;x<64;x++) { const u8 *p=pixels+4*(64*(47-y)+x); s32 r=p[0]-(s32)(x*4),g=p[1]-(s32)(y*5); CHECK(r>-24 && r<24 && g>-24 && g<24 && p[3]==255); }
    CHECK(!cellJpgDecClose(decoder,stream) && !cellJpgDecDestroy(decoder) && (u32)cellPngDecOpen(9,&stream,&source,&open)==0x80611203u);
    // Threads
    u32 start[2]; descriptor(start,(void*)worker);
    CHECK(!cellSyncMutexInitialize(&mutex) && !cellSyncBarrierInitialize(&barrier,THREADS) && !cellSyncQueueInitialize(queue,ring,16,8));
    for (u32 i=0;i<THREADS;i++) { u64 id; CHECK(!sys_ppu_thread_create(&id,start,i,1000,16384,0,"sync")); }
    u32 item[4] ALIGN(16),next[THREADS]={0};
    for (u32 i=0;i<THREADS*ITEMS;i++) { CHECK(!cellSyncQueuePop(queue,item)); CHECK(item[0]<THREADS && item[1]==next[item[0]] && item[2]==item[0]*1000+item[1]); ++next[item[0]]; }
    CHECK(!cellSyncBarrierWait(&barrier) && counter==THREADS*ROUNDS && (u32)cellSyncQueueTryPop(queue,item)==0x8041010au && !cellSyncQueueSize(queue));
    _sys_printf("FILESYSTEM files, PNG, JPEG, %d locks, %d queue items",THREADS*ROUNDS,THREADS*ITEMS);
    return 42;
}
