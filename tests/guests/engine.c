// SPDX-License-Identifier: MIT
// GAMEENGINE: a small open world. A streaming thread reads terrain from the disk and SPU jobs
// expand it, other jobs blend and place the inhabitants, a third thread mixes the music, and
// the main thread flies over it with textures, lighting and fog. The record is kept in a save.
// Left stick steers, R2 speeds up, Start ends. Without a controller it plays by itself.
#include "gcm.h"
extern const u8 job[]; extern const u32 job_size;
extern s32 cellSpursInitialize(void *,s32,s32,s32,u32),cellSpursFinalize(void *),cellSpursCreateJobChain(void *,void *,const u64 *,u32,u32,const u8 *,u32,u32,u32,u32),cellSpursKickJobChain(void *,u8),cellSpursShutdownJobChain(void *),cellSpursJoinJobChain(void *),cellSpursJobChainGetError(void *,u32 *);
extern s32 cellFsOpen(const char *,s32,s32 *,const void *,u64),cellFsClose(s32),cellFsRead(s32,void *,u64,u64 *),cellFsWrite(s32,const void *,u64,u64 *),cellFsMkdir(const char *,s32);
extern s32 cellPngDecCreate(u32 *,const void *,void *),cellPngDecOpen(u32,u32 *,const void *,void *),cellPngDecReadHeader(u32,u32,void *),cellPngDecSetParameter(u32,u32,const void *,void *),cellPngDecDecodeData(u32,u32,void *,const void *,void *),cellPngDecClose(u32,u32),cellPngDecDestroy(u32);
extern s32 cellSyncQueueInitialize(void *,void *,u32,u32),cellSyncQueuePush(void *,const void *),cellSyncQueuePop(void *,void *);
extern s32 cellAudioInit(void),cellAudioQuit(void),cellAudioPortOpen(void *,u32 *),cellAudioPortStart(u32),cellAudioPortStop(u32),cellAudioPortClose(u32),cellAudioGetPortConfig(u32,void *);
extern s32 cellAudioCreateNotifyEventQueue(u32 *,u64 *),cellAudioSetNotifyEventQueue(u64),cellAudioRemoveNotifyEventQueue(u64);
extern s32 cellSaveDataAutoSave2(u32,const char *,u32,void *,void *,void *,u32,void *),cellSaveDataAutoLoad2(u32,const char *,u32,void *,void *,void *,u32,void *);
extern void *_sys_malloc(u32); extern void _sys_free(void *);
enum { SIDE=33, WORDS=SIDE*SIDE+3, CHUNK=16, SLOTS=4, STRIPE=2*SIDE*32, CREATURES=24, POINTS=96, FRAMES=120, TERRAIN=ASSETS+0x10000, SLOT_BYTES=0x12000, HERD=TERRAIN+SLOTS*SLOT_BYTES, PICTURE=HERD+2*CREATURES*POINTS*32, WORLD=12 };
#define FOLDER "/dev_hdd0/game/PS3NX2GE"
typedef struct { u64 binary; u16 size,list; u32 high,both,input,output; u16 stack,scratch; u32 cache_high,cached; u32 pad[2]; u32 rest[52]; } Job;
typedef struct { u32 count,stride; u64 jobs; } List;
typedef struct { s32 id; u32 *packed; u32 packed_bytes; u32 *heights; volatile u32 ready; } Chunk; // ready: 1 on disk queue, 2 expanded, 3 in local memory
static u8 instance[4096] ALIGN(128),animation[512] ALIGN(128),streaming[512] ALIGN(128);
static Job blend[CREATURES] ALIGN(128),place[CREATURES] ALIGN(128),unpack ALIGN(128);
static List blend_list ALIGN(16),place_list ALIGN(16);
// Command lists end in a jump to itself. The PPU starts the next round by replacing it with a jump to the other half.
static u64 herd_commands[2][16] ALIGN(128),stream_commands[2][16] ALIGN(128),herd_start[2] ALIGN(16),stream_start[2] ALIGN(16);
static float poses[2][POINTS][4] ALIGN(128),body[CREATURES][POINTS][4] ALIGN(128),matrix[CREATURES][16] ALIGN(128),stride[CREATURES][4] ALIGN(128),placed[CREATURES][POINTS][4] ALIGN(128);
static u32 done[32] ALIGN(128); static Chunk chunk[SLOTS];
static u32 requests[8] ALIGN(32); static u8 request_ring[8*16] ALIGN(16);
static const u8 priority[8]={2,2,2,2,2,2,2,2};
static volatile u32 stop,loads,unloads,failures; static u32 blocks_played; static volatile float energy;
static volatile u32 *count(u32 i) { return done+i; }
static void sleep(u32 us) { lv2(141,us,0,0,0,0,0); }
static float height_at(s32 x,s32 z) { return sine((float)x*.21f)*1.5f+cosine((float)z*.17f)*1.3f+sine((float)(x+z)*.07f)*2.f; }
static u32 quantized(s32 x,s32 z) { return (u32)(s32)((height_at(x,z)+8)*8); } // eighths, plateaus that compress
static void chunk_path(char *p,s32 id) { const char *s=FOLDER "/TERRAIN0.RLE"; u32 i=0; for (;s[i];i++) p[i]=s[i]; p[i]=0; p[sizeof FOLDER+7]=(char)('A'+id); }
// ---- First run: writes the world to the disk
static u32 crc_of(const u8 *p,u32 n) { u32 c=~0u; while (n--) { c^=*p++; for (u32 k=0;k<8;k++) c=c>>1^(0xedb88320u&-(c&1)); } return ~c; }
static u8 *big(u8 *p,u32 v) { p[0]=(u8)(v>>24); p[1]=(u8)(v>>16); p[2]=(u8)(v>>8); p[3]=(u8)v; return p+4; }
static int write_file(const char *path,const void *p,u32 n) { s32 fd; u64 done_bytes=0; if (cellFsOpen(path,0100|01000|1,&fd,0,0)) return 0; cellFsWrite(fd,p,n,&done_bytes); return !cellFsClose(fd) && done_bytes==n; }
static int build_world(void) {
    static u32 packed[2*WORDS];
    for (s32 id=0;id<WORLD;id++) {
        u32 n=0,run=0,last=0; char path[64];
        for (u32 i=0;i<WORDS;i++) { u32 v=i<SIDE*SIDE?quantized((s32)(i%SIDE),id*(SIDE-1)+(s32)(i/SIDE)):0; if (run && v==last) { ++run; continue; } if (run) { packed[n++]=run; packed[n++]=last; } last=v; run=1; }
        packed[n++]=run; packed[n++]=last; packed[n++]=0; packed[n++]=0;
        chunk_path(path,id);
        if (!write_file(path,packed,4*n)) return 0;
    }
    // A picture as a PNG with stored blocks
    enum { T=128,ROW=1+3*T };
    static u8 rows[T*ROW],png[T*ROW+256];
    for (u32 y=0;y<T;y++) for (u32 x=0;x<T;x++) { u8 *p=rows+y*ROW+1+3*x; u32 v=(x*13^y*7^(x*y>>3))&31,line=!((x^y)&15); p[0]=(u8)(70+v+line*30); p[1]=(u8)(110+v*2+line*30); p[2]=(u8)(60+v); }
    u8 *p=png; static const u8 head[8]={0x89,'P','N','G',13,10,26,10}; for (u32 i=0;i<8;i++) *p++=head[i];
    u8 *c=p=big(p,13); *p++='I'; *p++='H'; *p++='D'; *p++='R'; p=big(p,T); p=big(p,T); *p++=8; *p++=2; *p++=0; *p++=0; *p++=0; p=big(p,crc_of(c,17));
    u8 *length=p; p+=4; c=p; *p++='I'; *p++='D'; *p++='A'; *p++='T'; *p++=0x78; *p++=1; *p++=1; *p++=(u8)sizeof rows; *p++=(u8)(sizeof rows>>8); *p++=(u8)~sizeof rows; *p++=(u8)(~sizeof rows>>8);
    u32 a=1,b=0; for (u32 i=0;i<sizeof rows;i++) { *p++=rows[i]; a=(a+rows[i])%65521; b=(b+a)%65521; }
    p=big(p,b<<16|a); big(length,(u32)(p-c-4)); p=big(p,crc_of(c,(u32)(p-c)));
    c=p=big(p,0); *p++='I'; *p++='E'; *p++='N'; *p++='D'; p=big(p,crc_of(c,4));
    return write_file(FOLDER "/GROUND.PNG",png,(u32)(p-png));
}
static int load_picture(void) {
    u32 decoder,stream,version,info[8],in[8]={0},open; u64 out[6],line=128*4,end[2];
    struct { u32 select,name; u64 offset; u32 size,memory,bytes,spu; } source={0,EA(FOLDER "/GROUND.PNG"),0,0,0,0,0};
    if (cellPngDecCreate(&decoder,info,&version) || cellPngDecOpen(decoder,&stream,&source,&open) || cellPngDecReadHeader(decoder,stream,info) || info[0]!=128) return 0;
    in[2]=20; in[3]=8; in[4]=1; in[5]=1; in[6]=255;
    return !cellPngDecSetParameter(decoder,stream,in,out) && !cellPngDecDecodeData(decoder,stream,local(PICTURE),&line,end) && !cellPngDecClose(decoder,stream) && !cellPngDecDestroy(decoder);
}
// ---- Jobs
static void prepare(Job *j,u32 mode,u32 out,u32 counter,u32 quads) { j->binary=EA(job); j->size=(u16)((job_size+15)/16); j->stack=512; u32 *u=j->rest+j->list/4; u[0]=mode; u[1]=out; u[2]=counter; u[3]=quads; }
static void element(Job *j,u32 i,const void *p,u32 n) { j->rest[2*i]=n; j->rest[2*i+1]=EA(p); }
enum { SYNC=2,NEXT=3,JOBLIST=6 };
#define JTS 0x800000012ull
static void launch(u64 half[2][16],u64 *start,u32 round,u32 tail) { half[round&1][tail]=JTS; __asm__ volatile("lwsync":::"memory"); *(volatile u64*)(round?half[~round&1]+tail:start)=EA(half[round&1])|NEXT; }
static void creatures(void) {
    for (u32 i=0;i<POINTS;i++) { // a flying ray of 16 quads... two wings, two poses
        u32 q=i/4,k=i%4; float side=q<12?-1.f:1.f; u32 s=q%12; float x=(float)(s%4+(k==1 || k==2)),z=(float)(s/4+(k>=2));
        for (u32 f=0;f<2;f++) { float *p=poses[f][i]; float lift=x*x*.09f; p[0]=side*x*.45f; p[1]=f?lift:-lift*.6f; p[2]=(z-1.5f)*.5f*(1-.18f*x); p[3]=1; }
    }
    for (u32 k=0;k<CREATURES;k++) {
        Job *j=blend+k;
        j->list=16; j->both=1; j->input=2*sizeof poses[0]; j->cached=16; element(j,0,poses[0],sizeof poses[0]); element(j,1,poses[1],sizeof poses[1]); element(j,2,stride[k],16); element(j,3,0,0);
        j->list=32; prepare(j,3,EA(body[k]),EA(done),POINTS); j->list=16;
        j=place+k;
        j->list=16; j->both=1; j->input=64+sizeof body[0]; element(j,0,matrix[k],64); element(j,1,body[k],sizeof body[0]);
        prepare(j,1,EA(placed[k]),EA(done+1),POINTS);
    }
    blend_list.count=place_list.count=CREATURES; blend_list.stride=place_list.stride=sizeof(Job); blend_list.jobs=EA(blend); place_list.jobs=EA(place);
    for (u32 i=0;i<2;i++) { u64 *c=herd_commands[i]; c[0]=EA(&blend_list)|JOBLIST; c[1]=SYNC; c[2]=EA(&place_list)|JOBLIST; c[3]=SYNC; c[4]=JTS; }
    herd_start[0]=stream_start[0]=JTS;
}
static void animate(float t,float cx,float cz) {
    for (u32 k=0;k<CREATURES;k++) {
        float a=t*(.35f+.02f*(float)(k%5))+(float)k*.9f,r=5+(float)(k%6)*1.6f,s=.55f+.1f*(float)(k%4),ca=cosine(a),sa=sine(a),*m=matrix[k];
        m[0]=ca*s; m[1]=0; m[2]=-sa*s; m[3]=0; m[4]=0; m[5]=s; m[6]=0; m[7]=0; m[8]=sa*s; m[9]=0; m[10]=ca*s; m[11]=0; m[12]=cx+r*ca; m[13]=4.6f+sine(a*2.1f)*.8f+(float)(k%3)*.7f; m[14]=cz-6-r*sa*.8f; m[15]=1;
        float w=.5f+.5f*sine(t*(5+(float)(k%4))+(float)k); for (u32 i=0;i<4;i++) stride[k][i]=w;
    }
}
// ---- Streaming thread: disk, then an SPU job
static void loader(u64 unused) {
    (void)unused;
    u32 expected=0;
    for (;;) {
        u32 item[4] ALIGN(16);
        cellSyncQueuePop(requests,item);
        if (item[0]==~0u) break;
        Chunk *c=chunk+item[0]; char path[64]; s32 fd; u64 n=0;
        chunk_path(path,(s32)item[1]);
        if (cellFsOpen(path,0,&fd,0,0) || cellFsRead(fd,c->packed,4096*2,&n) || cellFsClose(fd) || !n) { ++failures; c->ready=2; continue; }
        c->packed_bytes=(u32)(n+127)&~127u;
        unpack.list=16; unpack.input=c->packed_bytes; unpack.output=4*WORDS+32; element(&unpack,0,c->packed,c->packed_bytes); element(&unpack,1,0,0); prepare(&unpack,2,EA(c->heights),EA(done+2),(4*WORDS+15)/16);
        stream_commands[expected&1][0]=EA(&unpack); stream_commands[expected&1][1]=SYNC;
        launch(stream_commands,stream_start,expected,2);
        ++expected;
        for (u32 i=0;i<40000 && *count(2)!=expected;i++) sleep(50);
        if (*count(2)!=expected) ++failures;
        ++loads; __asm__ volatile("sync":::"memory"); c->ready=2;
    }
    sys_ppu_thread_exit(0);
}
static void music(u64 unused) {
    (void)unused;
    struct { u64 channels,blocks,attribute; u32 level,pad; } ALIGN(8) want={2,8,0,0,0}; struct { u32 index,status; u64 channels,blocks; u32 size,data; } ALIGN(8) got;
    u32 port=0,queue=0; u64 key=0,event[4];
    if (cellAudioInit() || cellAudioCreateNotifyEventQueue(&queue,&key) || cellAudioSetNotifyEventQueue(key) || cellAudioPortOpen(&want,&port) || cellAudioGetPortConfig(port,&got) || cellAudioPortStart(port)) sys_ppu_thread_exit(1);
    static const float chord[4][3]={{110,164.81f,220},{98,146.83f,196},{130.81f,196,261.63f},{87.31f,130.81f,174.61f}};
    float phase[3]={0,0,0},wind=0; u32 seed=3,at=0;
    while (!stop) {
        if (queue_receive(queue,event,100000)) continue;
        u64 now=*(volatile u64*)(u64)got.index; float *out=(float*)(u64)(got.data+(u32)((now+2)%got.blocks)*2048); const float *c=chord[at++/280%4];
        for (u32 i=0;i<256;i++) {
            float v=0; for (u32 k=0;k<3;k++) { phase[k]+=c[k]/48000; if (phase[k]>=1) phase[k]-=1; float t=phase[k]<.5f?phase[k]*4-1:3-phase[k]*4; v+=t*.09f; }
            seed=seed*1664525u+1013904223u; wind+=((float)(s32)seed/2147483648.f-wind)*.02f;
            out[2*i]=v+wind*energy; out[2*i+1]=v-wind*energy*.6f;
        }
        ++blocks_played;
    }
    cellAudioPortStop(port); cellAudioPortClose(port); cellAudioRemoveNotifyEventQueue(key); lv2(129,queue,1,0,0,0,0); cellAudioQuit();
    sys_ppu_thread_exit(0);
}
// ---- Record in a save
typedef struct { s32 result; u32 progress; s32 need; u32 message,user; } Result;
typedef struct { u32 operation,reserved,type; u8 key[16]; u32 name,offset,size,room,buffer; } FileSet;
static struct { u32 magic,runs,distance; } record ALIGN(16); static u32 step; static struct { char text[1280]; u32 attribute,level; char list[8],rest[256]; } param;
static void save_stat(Result *r,u32 *g,u32 *s) { (void)r; (void)g; static const char t[]="PS3NX2 GAMEENGINE"; for (u32 i=0;i<sizeof t;i++) param.text[i]=t[i]; s[0]=EA(&param); step=0; }
static void load_stat(Result *r,u32 *g,u32 *s) { (void)s; step=0; if (g[1]) r->result=-4; }
static void save_file(Result *r,u32 *g,FileSet *s) { (void)g; if (step++) { r->result=1; return; } s->operation=1; s->name=EA("RECORD.BIN"); s->size=s->room=sizeof record; s->buffer=EA(&record); }
static void load_file(Result *r,u32 *g,FileSet *s) { (void)g; if (step++) { r->result=1; return; } s->name=EA("RECORD.BIN"); s->size=s->room=sizeof record; s->buffer=EA(&record); }
// ---- Drawing
static void build_chunk(u32 slot) { // heights to strips in local memory
    Chunk *c=chunk+slot; float *v=(float*)local(TERRAIN+slot*SLOT_BYTES);
    #define H(x,z) ((float)(s32)c->heights[(z)*SIDE+(x)]*.125f-8.f)
    for (u32 z=0;z<SIDE-1;z++) for (u32 x=0;x<SIDE;x++) for (u32 k=0;k<2;k++) {
        u32 zz=z+k,l=x?x-1:x,r=x<SIDE-1?x+1:x,u=zz?zz-1:zz,d=zz<SIDE-1?zz+1:zz;
        float nx=(H(l,zz)-H(r,zz))*.5f,nz=(H(x,u)-H(x,d))*.5f,n=1/fsqrt(nx*nx+nz*nz+1);
        *v++=((float)x-(SIDE-1)*.5f)*1.0f; *v++=H(x,zz); *v++=-(float)(c->id*(SIDE-1)+(s32)zz); *v++=1; *v++=nx*n; *v++=n; *v++=-nz*n; *v++=0;
    }
    #undef H
    c->ready=3;
}
static void programs(void) {
    fp_begin(SHADERS); // ground: picture from the position, light, fog
    fp(FMUL,1,5,4,0,0,FI,FC,0); fp_const(.23f,0,.23f,0);
    fp(FTEX,2,15,0,0,0,SW(FT(1),0x88),0,0);
    fp(FMOV,3,7,1,0,0,FI,0,0); fp(FMUL,2,7,0,0,0,FT(2),FT(3),0);
    fp(FMOV,1,1,5,0,1u<<31,FI,0,0); fp(FLRP,0,7,0,0,0,SW(FT(1),0),FC,FT(2)); fp_const(.62f,.72f,.86f,1); fp(FMOV,0,8,0,0,1,FC,0,0); fp_const(1,1,1,1);
    fp_begin(SHADERS+0x400); // inhabitants
    fp(FMOV,1,1,5,0,1u<<31,FI,0,0); fp(FLRP,0,7,1,0,0,SW(FT(1),0),FC,FI); fp_const(.62f,.72f,.86f,1); fp(FMOV,0,8,0,0,1,FC,0,0); fp_const(1,1,1,1);
}
static void world_program(void) { // c0-3 view projection, c4 color, c5 sun, c6 ambient, range
    vp_begin();
    for (u32 i=0;i<4;i++) vp(VDP4,1,31,8>>i,0,i,VI,VC,0,0);
    vp(VMOV,63,0,15,0,0,VT(1),0,0,0);
    vp(VMOV,6,31,15,0,6,VC,0,0,0);
    vp(VDP3,5,31,8,1,5,VI,VC,0,0);
    vp(10,5,31,8,0,0,VT(5),XXXX<<8|6<<2|1,0,0);
    vp(VMUL,63,1,15,0,4,XXXX<<8|5<<2|1,VC,0,0);
    vp(VMOV,63,7,15,0,0,VI,0,0,0);
    vp(VMUL,1,31,1,0,0,VT(1),YYYY<<8|6<<2|1,0,0);
    vp(VMOV,63,8,15,0,0,WWWW<<8|1<<2|1,0,0,1);
    vp_end(3,1|1<<14|1<<15);
}
int main(void) {
    static u32 opd[6][2]; const void *functions[6]={(void*)loader,(void*)music,(void*)save_stat,(void*)save_file,(void*)load_stat,(void*)load_file};
    for (u32 i=0;i<6;i++) descriptor(opd[i],functions[i]);
    CHECK(graphics_start() && !cellPadInit(7));
    cellFsMkdir("/dev_hdd0/game",0777); cellFsMkdir(FOLDER,0777);
    CHECK(build_world() && load_picture());
    static struct { u32 dirs,files,reserved[6],size,buffer; } saves={4,4,{0},1024,0}; static u8 scratch[1024] ALIGN(16); saves.buffer=EA(scratch);
    if (cellSaveDataAutoLoad2(0,"PS3NX2GE01",0,&saves,opd[4],opd[5],0,0) || record.magic!=0x47453031) { record.magic=0x47453031; record.runs=record.distance=0; }
    u32 previous=record.runs;
    CHECK(!cellSpursInitialize(instance,5,100,1000,0));
    creatures(); programs();
    CHECK(!cellSpursCreateJobChain(instance,animation,herd_start,256,8,priority,4,1,0,1) && !cellSpursCreateJobChain(instance,streaming,stream_start,256,1,priority,1,1,0,1) && !cellSpursKickJobChain(animation,4) && !cellSpursKickJobChain(streaming,1));
    CHECK(!cellSyncQueueInitialize(requests,request_ring,16,8));
    u64 threads[2]; CHECK(!sys_ppu_thread_create(threads,opd[0],0,900,16384,1,"stream") && !sys_ppu_thread_create(threads+1,opd[1],0,500,16384,1,"music"));
    float x=0,z=-6,speed=.42f,turn=0; u32 frame=0,held=0; s32 wanted=0;
    for (u32 i=0;i<SLOTS;i++) chunk[i].id=-1;
    for (;;frame++) {
        static PadData pad; s32 connected=!cellPadGetData(0,&pad) && pad.length>0;
        u32 buttons=connected?(u32)pad.half[2]<<8|pad.half[3]:0,pressed=buttons&~held; held=buttons;
        float sx=connected?((float)pad.half[6]-128)/128:sine((float)frame*.03f)*.5f; if (sx*sx<.01f) sx=0;
        speed+=((buttons&2?.9f:.42f)-speed)*.05f; energy=speed*.4f; turn+=(sx-turn)*.1f; x+=turn*.25f; if (x>9) x=9; if (x<-9) x=-9; z-=speed;
        if (pressed&0x0800 || frame==(connected?0xffffffffu:FRAMES)) break;
        float travel=-z; if (travel>(WORLD-3)*(SIDE-1)) { z+=(WORLD-4)*(SIDE-1); travel=-z; } // around the world
        // Stream: the chunk below and the two ahead stay, others leave
        wanted=(s32)(travel/(SIDE-1));
        for (u32 i=0;i<SLOTS;i++) {
            Chunk *c=chunk+i;
            if (c->id>=0 && c->ready==3 && (c->id<wanted || c->id>wanted+2)) { _sys_free(c->packed); _sys_free(c->heights); c->packed=c->heights=0; c->id=-1; c->ready=0; ++unloads; }
        }
        for (s32 id=wanted;id<=wanted+2;id++) {
            u32 have=0,empty=SLOTS; for (u32 i=0;i<SLOTS;i++) { have|=chunk[i].id==id; if (chunk[i].id<0) empty=i; }
            if (have || empty==SLOTS) continue;
            Chunk *c=chunk+empty; c->id=id; c->packed=(u32*)_sys_malloc(4096*2+128); c->heights=(u32*)_sys_malloc(4*WORDS+128); CHECK(c->packed && c->heights);
            c->ready=1; u32 item[4] ALIGN(16)={empty,(u32)id,0,0}; cellSyncQueuePush(requests,item);
        }
        animate((float)frame*.0333f,x,z);
        launch(herd_commands,herd_start,frame,4);
        for (u32 i=0;i<SLOTS;i++) if (chunk[i].id>=0 && chunk[i].ready==2) build_chunk(i);
        frame_begin(0xff9eb8db);
        float view[16],proj[16],m[16],s=.30f,cc=.954f,eye=6.2f;
        float roll=turn*.25f,cr=cosine(roll),sr=sine(roll),move[16]={1,0,0,-x, 0,1,0,-eye, 0,0,1,-z-3, 0,0,0,1},tilt[16]={cr,-sr*cc,-sr*s,0, sr,cr*cc,cr*-s,0, 0,s,cc,0, 0,0,0,1};
        multiply(view,tilt,move); perspective(proj,1.5f,16.f/9,.4f,90); multiply(m,proj,view); constants(0,m,4);
        { float k[12]={1.5f,1.4f,1.25f,1, .42f,.80f,.42f,0, .30f,.0145f,0,0}; constants(4,k,3); }
        put1(0xa74,1); put1(0xa70,1); put1(0xa6c,0x201); put1(0x183c,0);
        world_program();
        texture(0,PICTURE,0xa5,128,128,512,1,2); fp_use(SHADERS,0x40);
        for (u32 i=0;i<SLOTS;i++) if (chunk[i].ready==3) { u32 base=TERRAIN+i*SLOT_BYTES; attribute(0,base,32,4); attribute(1,base+16,32,4); for (u32 k=0;k<SIDE-1;k++) draw(6,k*2*SIDE,2*SIDE); }
        // The SPUs answer for this frame before its inhabitants are copied out
        u32 herd=(frame+1)*CREATURES;
        for (u32 i=0;i<100000 && *count(1)<herd;i++) sleep(20);
        CHECK(*count(1)>=herd);
        float *out=(float*)local(HERD+(frame&1)*CREATURES*POINTS*32);
        for (u32 k=0;k<CREATURES;k++) for (u32 i=0;i<POINTS;i+=4) {
            const float *a=placed[k][i],*b=placed[k][i+1],*d=placed[k][i+3]; float e[3],f[3],n[3];
            for (u32 q=0;q<3;q++) { e[q]=b[q]-a[q]; f[q]=d[q]-a[q]; }
            n[0]=f[1]*e[2]-f[2]*e[1]; n[1]=f[2]*e[0]-f[0]*e[2]; n[2]=f[0]*e[1]-f[1]*e[0]; float l=n[0]*n[0]+n[1]*n[1]+n[2]*n[2]; l=l>1e-9f?1/fsqrt(l):0; if (n[1]<0) l=-l;
            for (u32 q=0;q<4;q++) { const float *p=placed[k][i+q]; for (u32 w=0;w<4;w++) *out++=p[w]; *out++=n[0]*l; *out++=n[1]*l; *out++=n[2]*l; *out++=0; }
        }
        fp_use(SHADERS+0x400,0x40); u32 base=HERD+(frame&1)*CREATURES*POINTS*32; attribute(0,base,32,4); attribute(1,base+16,32,4);
        for (u32 k=0;k<CREATURES;k++) { float h=(float)(k%6)/6,color[4]={.95f-.5f*h,.35f+.4f*h,.25f+.7f*h,1}; constants(4,color,1); draw(8,k*POINTS,POINTS); }
        show();
    }
    // Check one expanded chunk against the function that made it, then close everything
    u32 good=0; for (u32 i=0;i<SLOTS;i++) if (chunk[i].ready==3) { ++good; for (u32 k=0;k<SIDE*SIDE;k+=7) CHECK(chunk[i].heights[k]==quantized((s32)(k%SIDE),chunk[i].id*(SIDE-1)+(s32)(k/SIDE))); }
    CHECK(good>=2 && !failures);
    u32 last[4] ALIGN(16)={~0u,0,0,0}; cellSyncQueuePush(requests,last); stop=1;
    u64 v; for (u32 i=0;i<2;i++) CHECK(!lv2(44,threads[i],(u64)&v,0,0,0,0) && !v);
    u32 cause; CHECK(!cellSpursJobChainGetError(animation,&cause) && !cellSpursJobChainGetError(streaming,&cause));
    CHECK(!cellSpursShutdownJobChain(animation) && !cellSpursJoinJobChain(animation) && !cellSpursShutdownJobChain(streaming) && !cellSpursJoinJobChain(streaming) && !cellSpursFinalize(instance));
    for (u32 i=0;i<SLOTS;i++) if (chunk[i].packed) { _sys_free(chunk[i].packed); _sys_free(chunk[i].heights); ++unloads; }
    CHECK(loads==unloads && loads>=4);
    ++record.runs; if ((u32)-z>record.distance) record.distance=(u32)-z;
    CHECK(!cellSaveDataAutoSave2(0,"PS3NX2GE01",0,&saves,opd[2],opd[3],0,0));
    _sys_printf("GAMEENGINE %d frames, %d chunks streamed, %d jobs, %d audio blocks, run %d%s",(int)frame,(int)loads,(int)(*count(0)+*count(1)+*count(2)),(int)blocks_played,(int)record.runs,previous?" with a save":"");
    return 42;
}
