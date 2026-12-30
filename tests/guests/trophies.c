// SPDX-License-Identifier: MIT
// TROPHIES: registers a trophy pack, reads its texts, unlocks everything and finds it again. Also sceNp without an account.
#include "guest.h"
extern const u8 pack[]; extern const u32 pack_size;
typedef struct { u32 all,platinum,gold,silver,bronze; } Counts;
typedef struct { Counts n; char title[128],text[1024]; u8 rest[4]; } Game;
typedef struct { s32 id; u32 grade; char name[128],text[1024]; u8 hidden,rest[3]; } Details;
typedef struct { u64 when; s32 id; u8 unlocked,rest[3]; } Data;
extern s32 sceNpTrophyInit(void *,u32,u32,u64),sceNpTrophyTerm(void),sceNpTrophyCreateHandle(u32 *),sceNpTrophyDestroyHandle(u32),sceNpTrophyAbortHandle(u32),
    sceNpTrophyCreateContext(u32 *,const void *,const void *,u64),sceNpTrophyDestroyContext(u32),sceNpTrophyRegisterContext(u32,u32,void *,u32,u64),sceNpTrophyGetRequiredDiskSpace(u32,u32,u64 *,u64),
    sceNpTrophyGetGameInfo(u32,u32,Game *,Counts *),sceNpTrophyUnlockTrophy(u32,u32,s32,u32 *),sceNpTrophyGetTrophyUnlockState(u32,u32,u32 *,u32 *),sceNpTrophyGetTrophyInfo(u32,u32,s32,Details *,Data *),
    sceNpTrophyGetGameProgress(u32,u32,s32 *),sceNpTrophyGetGameIcon(u32,u32,void *,u32 *),sceNpTrophyGetTrophyIcon(u32,u32,s32,void *,u32 *);
extern s32 sceNpInit(u32,void *),sceNpTerm(void),sceNpManagerGetStatus(s32 *),sceNpManagerGetNpId(void *),sceNpBasicGetEvent(void *,void *,void *,void *),cellSysutilCheckCallback(void);
extern s32 cellFsOpen(const char *,s32,s32 *,const void *,u64),cellFsClose(s32),cellFsWrite(s32,const void *,u64,u64 *),cellFsMkdir(const char *,s32),cellFsRmdir(const char *),cellFsUnlink(const char *);
static const struct { char data[10]; u8 number,rest; } who={"PS3NX2LAB",0,0};
static u8 sign[160]={0xb9,0xdd,0xe1,0x3b,1},pool[131072] ALIGN(16),icon[65536] ALIGN(16);
static Game game; static Counts got; static Details d; static Data v;
static int same(const char *a,const char *b) { while (*a && *a==*b) { ++a; ++b; } return *a==*b; }
static u32 first,refuse,seen[10],order=1,before,sum;
static s32 status(u32 context,u32 state,s32 done,s32 of,u32 user) {
    sum+=context+user;
    if (state<5) { first=state; return refuse?-1:0; }
    if (state<before || done>of) order=0;
    before=state; ++seen[state];
    return 0;
}
static u32 opd[2];
#define HOME "/dev_hdd0/home/00000001/trophy/PS3NX2LAB_00"
static void clean(void) {
    static const char *const files[]={HOME "/TROPCONF.SFM",HOME "/ICON0.PNG",HOME "/TROP000.PNG",HOME "/TROP001.PNG",HOME "/TROP002.PNG",HOME "/TROP003.PNG",HOME "/UNLOCKED.DAT"};
    for (u32 i=0;i<7;i++) cellFsUnlink(files[i]);
    cellFsRmdir(HOME);
}
int main(void) {
    s32 fd,percent; u32 context,handle,size,flags[4],count,platinum; u64 n,need;
    descriptor(opd,(const void*)status);
    static const char *const folders[]={"/dev_hdd0/game","/dev_hdd0/game/HOMEBREW","/dev_hdd0/game/HOMEBREW/TROPDIR","/dev_hdd0/game/HOMEBREW/TROPDIR/PS3NX2LAB_00"};
    for (u32 i=0;i<4;i++) cellFsMkdir(folders[i],0777);
    CHECK(!cellFsOpen("/dev_hdd0/game/HOMEBREW/TROPDIR/PS3NX2LAB_00/TROPHY.TRP",01101,&fd,0,0));
    CHECK(!cellFsWrite(fd,pack,pack_size,&n) && n==pack_size && !cellFsClose(fd));
    clean();
    CHECK((u32)sceNpTrophyCreateHandle(&handle)==0x80022902u && !sceNpTrophyInit(pool,sizeof pool,0xffffffffu,0) && (u32)sceNpTrophyInit(pool,sizeof pool,0xffffffffu,0)==0x80022901u);
    sign[4]=2; CHECK((u32)sceNpTrophyCreateContext(&context,&who,sign,0)==0x80022918u); sign[4]=1;
    CHECK(!sceNpTrophyCreateContext(&context,&who,sign,0) && !sceNpTrophyCreateHandle(&handle));
    CHECK((u32)sceNpTrophyGetGameInfo(context,handle,&game,&got)==0x80022904u); // not registered yet
    CHECK(!sceNpTrophyGetRequiredDiskSpace(context,handle,&need,0) && need>1000);
    refuse=1; CHECK((u32)sceNpTrophyRegisterContext(context,handle,opd,7,0)==0x8002290fu && first==1); refuse=0;
    CHECK(!sceNpTrophyRegisterContext(context,handle,opd,7,0) && first==1);
    for (u32 i=0;i<40;i++) cellSysutilCheckCallback();
    CHECK(order && seen[5]==4 && seen[6]==4 && seen[7]==5 && seen[8]==1);
    CHECK(!sceNpTrophyGetRequiredDiskSpace(context,handle,&need,0) && !need);
    CHECK(!sceNpTrophyGetGameInfo(context,handle,&game,&got) && game.n.all==4 && game.n.platinum==1 && game.n.gold==1 && game.n.silver==1 && game.n.bronze==1 && !got.all);
    CHECK(same(game.title,"Laboratory") && same(game.text,"Cuatro trofeos"));
    CHECK((u32)sceNpTrophyGetTrophyInfo(context,handle,2,&d,&v)==0x80022913u && (u32)sceNpTrophyGetTrophyInfo(context,handle,4,&d,&v)==0x80022920u);
    CHECK(!sceNpTrophyGetTrophyInfo(context,handle,1,&d,&v) && d.grade==4 && same(d.name,"Primer paso") && !v.unlocked);
    CHECK((u32)sceNpTrophyUnlockTrophy(context,handle,0,&platinum)==0x80022914u);
    CHECK(!sceNpTrophyUnlockTrophy(context,handle,1,&platinum) && platinum==0xffffffffu && (u32)sceNpTrophyUnlockTrophy(context,handle,1,&platinum)==0x80022915u);
    size=0; CHECK((u32)sceNpTrophyGetTrophyIcon(context,handle,3,0,&size)==0x80022912u && !sceNpTrophyGetTrophyIcon(context,handle,1,0,&size) && size>100);
    CHECK(size<sizeof icon && !sceNpTrophyGetTrophyIcon(context,handle,1,icon,&size) && icon[0]==0x89 && icon[1]=='P' && !sceNpTrophyGetGameIcon(context,handle,icon,&size));
    CHECK(!sceNpTrophyUnlockTrophy(context,handle,2,&platinum) && platinum==0); // the last one the platinum needs
    CHECK(!sceNpTrophyGetGameProgress(context,handle,&percent) && percent==75);
    CHECK(!sceNpTrophyGetTrophyInfo(context,handle,2,&d,&v) && d.hidden==1 && same(d.name,"Secreto & más") && v.unlocked && v.when);
    // A new start finds the set installed and the record kept
    CHECK(!sceNpTrophyDestroyContext(context) && !sceNpTrophyTerm() && !sceNpTrophyInit(pool,sizeof pool,0xffffffffu,0));
    CHECK(!sceNpTrophyCreateHandle(&handle) && !sceNpTrophyCreateContext(&context,&who,sign,1));
    CHECK(!sceNpTrophyGetTrophyUnlockState(context,handle,flags,&count) && count==4 && flags[0]==7 && !flags[1]);
    CHECK((u32)sceNpTrophyUnlockTrophy(context,handle,3,&platinum)==0x8002290eu); // read only
    CHECK(!sceNpTrophyDestroyContext(context) && !sceNpTrophyCreateContext(&context,&who,sign,0) && !sceNpTrophyRegisterContext(context,handle,opd,7,0) && first==3);
    CHECK(!sceNpTrophyGetGameProgress(context,handle,&percent) && percent==75);
    CHECK(!sceNpTrophyAbortHandle(handle) && (u32)sceNpTrophyGetGameProgress(context,handle,&percent)==0x80022910u && !sceNpTrophyDestroyHandle(handle) && !sceNpTrophyTerm());
    s32 online=5;
    CHECK((u32)sceNpManagerGetStatus(&online)==0x8002aa01u && !sceNpInit(sizeof pool,pool) && !sceNpManagerGetStatus(&online) && online==-1);
    CHECK((u32)sceNpManagerGetNpId(icon)==0x8002aa0cu && (u32)sceNpBasicGetEvent(icon,icon,icon,icon)==0x8002a66du && !sceNpTerm());
    _sys_printf("TROPHIES 4 in a pack of %d bytes, 3 unlocked and found again, offline sceNp",(int)pack_size);
    return 42;
}
