// SPDX-License-Identifier: MIT
// SPURS Workload Lab: real SPU tasks scheduled over several SPUs.
#include "guest.h"
extern const u8 spurs_task[]; extern const u32 spurs_task_size;
extern s32 cellSpursInitialize(void *,s32,s32,s32,u32),cellSpursFinalize(void *),cellSpursGetNumSpuThread(void *,u32 *);
extern s32 cellSpursCreateTaskset(void *,void *,u64,const u8 *,u32),cellSpursShutdownTaskset(void *),cellSpursJoinTaskset(void *);
extern s32 cellSpursCreateTask(void *,u32 *,const void *,void *,u32,const u32 *,const u32 *),_cellSpursSendSignal(void *,u32);
extern s32 _cellSpursEventFlagInitialize(void *,void *,void *,u32,u32),cellSpursEventFlagSet(void *,u16),cellSpursEventFlagClear(void *,u16);
extern s32 cellSpursEventFlagAttachLv2EventQueue(void *),cellSpursEventFlagWait(void *,u16 *,u32),cellSpursEventFlagTryWait(void *,u16 *,u32);
static u8 instance[4096] ALIGN(128),taskset[6400] ALIGN(128),second[6400] ALIGN(128),flag[512] ALIGN(128);
static float data[0x2100] ALIGN(128);
static u32 words[64] ALIGN(128);
enum { CONTEXT=0x400+0x3d000 };
static u8 context[5][CONTEXT] ALIGN(128);
static const u8 priority[8]={8,8,8,8,8,8,8,8},high[8]={1,1,1,1,1,1,1,1};
static const u32 whole[4]={0x03ffffff,0xffffffff,0xffffffff,0xffffffff};
static void sleep(u32 us) { lv2(141,us,0,0,0,0,0); }
static int task(void *set,u32 *id,u32 mode,u32 ea,u32 index,u32 count,void *area) {
    u32 args[4]={mode,ea,index,count};
    return cellSpursCreateTask(set,id,spurs_task,area,area?CONTEXT:0,area?whole:0,args);
}
static volatile u32 *watch(u32 i) { return words+i; }
int main(void) {
    u32 n=0,id[16];
    CHECK(sizeof data>=0x8400 && spurs_task_size>1000);
    CHECK(!cellSpursInitialize(instance,5,100,1000,0) && !cellSpursGetNumSpuThread(instance,&n) && n==5);
    CHECK((u32)cellSpursCreateTaskset(instance,taskset+16,0,priority,5)==0x80410910u); // alignment
    CHECK(!cellSpursCreateTaskset(instance,taskset,0x1234,priority,5) && !cellSpursCreateTaskset(instance,second,0,high,2));
    // Vector work spread over the SPUs. Expected results come from the PPU.
    u32 expect=0;
    static float want[8192];
    for (u32 i=0;i<8192;i++) { data[i]=(float)(s32)(i*7%1000)-250.f; want[i]=data[i]*2.5f+1.f; expect+=(u32)(s32)want[i]; }
    ((u32*)data)[8192]=((u32*)data)[8193]=0;
    for (u32 i=0;i<8;i++) CHECK(!task(taskset,id+i,1,EA(data),i,0,0));
    for (u32 i=0;i<20000 && ((volatile u32*)data)[8193]!=8;i++) sleep(50);
    CHECK(((u32*)data)[8193]==8 && ((u32*)data)[8192]==expect);
    for (u32 i=0;i<8192;i++) CHECK(data[i]==want[i]);
    // Signals with context switches. Five waiting tasks share SPUs with yielding ones.
    for (u32 i=0;i<5;i++) CHECK(!task(taskset,id+i,2,EA(words),i,4,context[i]));
    for (u32 round=1;round<=4;round++) {
        for (u32 i=0;i<5;i++) CHECK(!_cellSpursSendSignal(taskset,id[i]));
        for (u32 i=0;i<20000 && *watch(0)<5*round;i++) sleep(50);
        CHECK(*watch(0)==5*round && !*watch(16));
    }
    sleep(200);
    CHECK((u32)_cellSpursSendSignal(taskset,id[0])==0x80410905u); // finished
    for (u32 i=0;i<3;i++) CHECK(!task(second,id+i,3,EA(words+1),i,10,context[i]));
    for (u32 i=0;i<20000 && *watch(1)<30;i++) sleep(50);
    CHECK(*watch(1)==30 && !*watch(17));
    // Errors: a task without a context area cannot wait
    CHECK(!task(taskset,id,5,EA(words+2),0,0,0));
    for (u32 i=0;i<20000 && !*watch(3);i++) sleep(50);
    CHECK(words[2]==0x8041090fu && words[3]==0x80410903u);
    // Event flag from this thread to two waiting tasks
    CHECK(!_cellSpursEventFlagInitialize(instance,taskset,flag,0,2));
    CHECK(!task(taskset,id,4,EA(flag),0,0x0101,context[0]) && !task(taskset,id+1,4,EA(flag),1,0x0030,context[1]));
    for (u32 i=0;i<20000 && *(volatile u16*)(flag+8)!=0xc000;i++) sleep(50);
    CHECK(*(u16*)(flag+8)==0xc000 && !cellSpursEventFlagSet(flag,0x0001) && !cellSpursEventFlagSet(flag,0x0030));
    for (u32 i=0;i<20000 && *(volatile u32*)(flag+0x100)!=0x30;i++) sleep(50);
    CHECK(*(u32*)(flag+0x100)==0x30 && !cellSpursEventFlagSet(flag,0x0100));
    for (u32 i=0;i<20000 && *(volatile u32*)(flag+0x100)!=0x131;i++) sleep(50);
    CHECK(*(u32*)(flag+0x100)==0x131 && !*(u16*)flag && !*(u16*)(flag+8) && !*(u16*)(flag+2));
    // The PPU side of a flag
    u16 bits=0x00f0;
    CHECK(!_cellSpursEventFlagInitialize(instance,0,flag+128,1,3) && (u32)cellSpursEventFlagTryWait(flag+128,&bits,0)==0x8041090au && (u32)cellSpursEventFlagWait(flag+128,&bits,0)==0x8041090fu);
    CHECK(!cellSpursEventFlagAttachLv2EventQueue(flag+128) && !cellSpursEventFlagSet(flag+128,0x0050) && !cellSpursEventFlagWait(flag+128,&bits,0) && bits==0x50 && !cellSpursEventFlagClear(flag+128,0x50) && !*(u16*)(flag+128));
    CHECK((u32)cellSpursFinalize(instance)==0x8041070fu); // tasksets still exist
    CHECK(!cellSpursShutdownTaskset(taskset) && !cellSpursJoinTaskset(taskset) && !cellSpursShutdownTaskset(second) && !cellSpursJoinTaskset(second) && !cellSpursFinalize(instance));
    _sys_printf("SPURS tasksets, vector tasks, signals, yields, event flags");
    return 42;
}
