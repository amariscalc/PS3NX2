// SPDX-License-Identifier: MIT
// SPURSJOBS: job chains with geometry, run length data and key frame animation.
#include "guest.h"
extern const u8 job[]; extern const u32 job_size;
extern s32 cellSpursInitialize(void *,s32,s32,s32,u32),cellSpursFinalize(void *);
extern s32 cellSpursCreateJobChain(void *,void *,const u64 *,u32,u32,const u8 *,u32,u32,u32,u32),cellSpursKickJobChain(void *,u8),cellSpursShutdownJobChain(void *),cellSpursJoinJobChain(void *);
extern s32 _cellSpursJobChainAttributeInitialize(u32,u32,void *,const u64 *,u32,u32,const u8 *,u32,u32,u32,u32,u32,u32,u32),cellSpursCreateJobChainWithAttribute(void *,void *,void *),cellSpursRunJobChain(void *);
extern s32 cellSpursJobGuardInitialize(void *,void *,u32,u8,u8),cellSpursJobGuardNotify(void *),cellSpursJobChainGetError(void *,u32 *),cellSpursAddUrgentCommand(void *,u64),cellSpursGetJobChainInfo(void *,void *);
typedef struct { u64 binary; u16 size,list; u32 high,both,input,output; u16 stack,scratch; u32 cache_high,cached; u32 pad[2]; u32 rest[52]; } Job; // 256 bytes
typedef struct { u32 count,stride; u64 jobs; } List;
enum { GEOMETRY=12, POINTS=512 };
static u8 instance[4096] ALIGN(128),chain[512] ALIGN(128),second[512] ALIGN(128),guard[128] ALIGN(128),attribute[512] ALIGN(16);
static Job jobs[GEOMETRY] ALIGN(128),unpack ALIGN(128),anim[4] ALIGN(128),empty ALIGN(128);
static float matrix[GEOMETRY][16] ALIGN(128),points[GEOMETRY][POINTS][4] ALIGN(128),moved[GEOMETRY][POINTS][4] ALIGN(128),keys[2][1024] ALIGN(128),pose[1024] ALIGN(128),blend[4] ALIGN(128);
static u32 runs[96] ALIGN(128),expanded[1024] ALIGN(128),done[32] ALIGN(128);
static List list ALIGN(16);
static u64 commands[32] ALIGN(128),sub[8] ALIGN(128);
static const u8 priority[8]={4,4,4,4,4,4,4,4};
enum { SYNC=2, NEXT=3, CALL=4, FLUSH=5, JOBLIST=6, ABORT=7, GUARD=15, RET=119, END=127 };
static void sleep(u32 us) { lv2(141,us,0,0,0,0,0); }
static void prepare(Job *j,u32 mode,u32 out,u32 counter,u32 quads) {
    j->binary=EA(job); j->size=(u16)((job_size+15)/16); j->stack=512;
    u32 *user=j->rest+(j->list+j->cached)/4;
    user[0]=mode; user[1]=out; user[2]=counter; user[3]=quads;
}
static void element(Job *j,u32 i,const void *p,u32 n) { j->rest[2*i]=n; j->rest[2*i+1]=EA(p); }
static volatile u32 *count(u32 i) { return done+i; }
int main(void) {
    CHECK(sizeof(Job)==256 && !cellSpursInitialize(instance,5,100,1000,0));
    // Geometry: every job owns a matrix and its points
    for (u32 k=0;k<GEOMETRY;k++) {
        for (u32 i=0;i<16;i++) matrix[k][i]=(float)(s32)((i*7+k*3)%11)*.25f-1.f;
        for (u32 i=0;i<POINTS;i++) for (u32 c=0;c<4;c++) points[k][i][c]=(float)(s32)((i*13+c*5+k)%64)*.5f-16.f;
        Job *j=jobs+k;
        j->list=16; j->both=1; j->input=64+16*POINTS;
        element(j,0,matrix[k],64); element(j,1,points[k],16*POINTS);
        prepare(j,1,EA(moved[k]),EA(done),POINTS);
    }
    list.count=GEOMETRY-2; list.stride=sizeof(Job); list.jobs=EA(jobs+2);
    // Run length data
    u32 total=0,r=0;
    for (;total<1000;r++) { u32 n=1+r*37%61; if (total+n>1024) n=1024-total; runs[2*r]=n; runs[2*r+1]=0x01010101u*r; total+=n; }
    if (total<1024) { runs[2*r]=1024-total; runs[2*r+1]=0xffffffff; ++r; }
    CHECK(2*r+2<=96);
    unpack.list=16; unpack.input=384; unpack.output=4096; element(&unpack,0,runs,384); element(&unpack,1,0,0); prepare(&unpack,2,EA(expanded),EA(done+1),256);
    // Animation after the geometry: the blend factor arrives through the cache list
    for (u32 i=0;i<1024;i++) { keys[0][i]=(float)(s32)i; keys[1][i]=(float)(s32)(1024-i)*2.f; }
    for (u32 i=0;i<4;i++) blend[i]=.25f;
    for (u32 k=0;k<4;k++) {
        Job *j=anim+k;
        j->list=16; j->both=1; j->input=2048; j->cached=16;
        element(j,0,keys[0]+256*k,1024); element(j,1,keys[1]+256*k,1024);
        element(j,2,blend,16); element(j,3,0,0);
        prepare(j,3,EA(pose+256*k),EA(done+2),64);
    }
    empty.list=0; prepare(&empty,4,0,EA(done+3),0);
    u32 n=0;
    commands[n++]=EA(jobs); commands[n++]=EA(jobs+1);
    commands[n++]=EA(&list)|JOBLIST;
    commands[n++]=EA(&unpack);
    commands[n++]=SYNC;
    commands[n++]=EA(sub)|CALL;
    commands[n++]=EA(guard)|GUARD;
    commands[n++]=EA(&empty);
    commands[n++]=END;
    sub[0]=EA(&empty); sub[1]=EA(&empty); sub[2]=RET;
    CHECK((u32)cellSpursCreateJobChain(instance,chain,commands,256,0,priority,5,1,0,1)==0x80410a02u);
    CHECK(!cellSpursCreateJobChain(instance,chain,commands,256,4,priority,5,1,0,1));
    CHECK(!cellSpursJobGuardInitialize(chain,guard,2,1,0));
    CHECK((u32)cellSpursRunJobChain(chain)==0x80410a09u && !cellSpursKickJobChain(chain,5));
    for (u32 i=0;i<40000 && (*count(0)!=GEOMETRY || *count(1)!=1 || *count(3)!=2);i++) sleep(50);
    CHECK(*count(0)==GEOMETRY && *count(1)==1);
    for (u32 k=0;k<GEOMETRY;k++) for (u32 i=0;i<POINTS;i++) for (u32 c=0;c<4;c++) {
        const float *p=points[k][i],*m=matrix[k];
        CHECK(moved[k][i][c]==p[0]*m[c]+p[1]*m[4+c]+p[2]*m[8+c]+p[3]*m[12+c]);
    }
    u32 at=0;
    for (u32 q=0;q<r;q++) for (u32 i=0;i<runs[2*q];i++) CHECK(expanded[at++]==runs[2*q+1]);
    CHECK(at==1024);
    sleep(300);
    CHECK(*count(3)==2);                                  // the guard holds the last job
    CHECK(!cellSpursJobGuardNotify(guard)); sleep(300); CHECK(*count(3)==2);
    CHECK(!cellSpursJobGuardNotify(guard) && (u32)cellSpursJobGuardNotify(guard)==0x8041070fu);
    for (u32 i=0;i<40000 && *count(3)!=3;i++) sleep(50);
    CHECK(*count(3)==3 && !cellSpursShutdownJobChain(chain) && !cellSpursJoinJobChain(chain));
    // Second chain with an attribute: animation, a jump, then an abort that halts it
    u32 slot=0;
    for (u32 k=0;k<4;k++) commands[slot++]=EA(anim+k);
    commands[slot++]=FLUSH; commands[slot++]=EA(sub+4)|NEXT; sub[4]=EA(&empty); sub[5]=ABORT; sub[6]=END;
    CHECK(!_cellSpursJobChainAttributeInitialize(3,0x36000100,attribute,commands,256,2,priority,3,1,0,1,0,256,0));
    CHECK(!cellSpursCreateJobChainWithAttribute(instance,second,attribute) && !cellSpursRunJobChain(second));
    for (u32 i=0;i<40000 && (*count(2)!=4 || *count(3)!=4);i++) sleep(50);
    CHECK(*count(2)==4 && *count(3)==4);
    for (u32 i=0;i<1024;i++) CHECK(pose[i]==keys[0][i]+(keys[1][i]-keys[0][i])*.25f);
    sleep(300);
    u32 cause=0,info[21] ALIGN(8);
    CHECK((u32)cellSpursJobChainGetError(second,&cause)==0x80410a1cu && cause==EA(sub+5));
    CHECK(!cellSpursGetJobChainInfo(second,info) && info[8]==EA(sub+5));
    CHECK(!cellSpursShutdownJobChain(second) && (u32)cellSpursJoinJobChain(second)==0x80410a1cu && !cellSpursFinalize(instance));
    _sys_printf("SPURSJOBS %d matrix jobs, %d words expanded, animation, guard, call, list, abort",GEOMETRY,(int)at);
    return 42;
}
