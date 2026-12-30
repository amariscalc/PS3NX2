// SPDX-License-Identifier: MIT
// LIBRARIES: Unicode conversion, memory pools shared by threads, the user and the music player.
#include "guest.h"
extern s32 UTF8stoUTF16s(const u8 *,u32 *,u16 *,u32 *),UTF16stoUTF8s(const u16 *,u32 *,u8 *,u32 *),UTF8stoUTF32s(const u8 *,u32 *,u32 *,u32 *),UTF32stoUTF8s(const u32 *,u32 *,u8 *,u32 *),UTF8stoUCS2s(const u8 *,u32 *,u16 *,u32 *),UTF16stoUTF32s(const u16 *,u32 *,u32 *,u32 *);
extern s32 UTF8toUTF32(const u8 *,u32 *),UTF32toUTF16(u32,u16 *),UTF16toUTF8(const u16 *,u8 *,u32 *),UCS2toUTF8(u16,u8 *);
extern s32 sys_mempool_create(u32 *,void *,u64,u64,u64),sys_mempool_free_block(u32,void *); extern void sys_mempool_destroy(u32),*sys_mempool_allocate_block(u32),*sys_mempool_try_allocate_block(u32); extern u64 sys_mempool_get_count(u32);
extern s32 cellUserInfoGetStat(u32,void *),cellUserInfoGetList(u32 *,u32 *,u32 *),cellSysutilGetSystemParamString(s32,char *,u32),cellSysutilEnableBgmPlayback(void),cellSysutilGetBgmPlaybackStatus(u8 *);
static u32 pool; static u8 chunk[8*256] ALIGN(16); static volatile u32 taken,clash; static u32 owner[8];
static void worker(u64 k) {
    for (u32 i=0;i<150;i++) {
        u8 *p=(u8*)sys_mempool_allocate_block(pool); u32 at=(u32)(p-chunk)/256;
        if (__sync_lock_test_and_set(owner+at,(u32)k+1)) ++clash;
        p[7]=(u8)k; if (i%3==0) lv2(43,0,0,0,0,0,0); if (p[7]!=(u8)k) ++clash;
        owner[at]=0; __asm__ volatile("lwsync":::"memory"); __sync_fetch_and_add(&taken,1); sys_mempool_free_block(pool,p);
    }
    sys_ppu_thread_exit(0);
}
int main(void) {
    static const u8 text[]="a\xc3\xb1\xe2\x82\xac\xf0\x9f\x8e\xae"; static const u16 wide[5]={0x61,0xf1,0x20ac,0xd83c,0xdfae}; static const u32 full[4]={0x61,0xf1,0x20ac,0x1f3ae};
    u16 w[16]; u32 f[16],n,room; u8 b[32];
    n=10; room=16; CHECK(!UTF8stoUTF16s(text,&n,w,&room) && room==5 && n==10); for (u32 i=0;i<5;i++) CHECK(w[i]==wide[i]);
    n=5; room=32; CHECK(!UTF16stoUTF8s(wide,&n,b,&room) && room==10); for (u32 i=0;i<10;i++) CHECK(b[i]==text[i]);
    n=10; room=16; CHECK(!UTF8stoUTF32s(text,&n,f,&room) && room==4 && f[3]==full[3]); n=4; room=0; CHECK(!UTF32stoUTF8s(full,&n,0,&room) && room==10); // only measures
    n=5; room=16; CHECK(!UTF16stoUTF32s(wide,&n,f,&room) && room==4 && f[2]==0x20ac);
    n=10; room=16; CHECK(UTF8stoUCS2s(text,&n,w,&room)==1 && n==4 && room==3); // no room for it in UCS-2
    n=10; room=2; CHECK(UTF8stoUTF16s(text,&n,w,&room)==2 && n==7 && room==2);
    n=3; room=16; CHECK(UTF8stoUTF16s((const u8*)"a\xc0\x80",&n,w,&room)==1 && n==2 && room==1); // overlong
    CHECK(UTF8toUTF32(text+3,f)==3 && f[0]==0x20ac && UTF32toUTF16(0x1f3ae,w)==2 && w[1]==0xdfae && UTF16toUTF8(wide+3,b,&room)==2 && room==4 && b[0]==0xf0 && !UCS2toUTF8(0xd800,b) && UCS2toUTF8(0x20ac,b)==3);
    CHECK((u32)sys_mempool_create(&pool,chunk,100,200,0)==0x80010002u && !sys_mempool_create(&pool,chunk,sizeof chunk,256,16) && sys_mempool_get_count(pool)==8);
    void *all[8]; for (u32 i=0;i<8;i++) { all[i]=sys_mempool_try_allocate_block(pool); CHECK(all[i]); }
    CHECK(!sys_mempool_try_allocate_block(pool) && !sys_mempool_get_count(pool));
    static u32 opd[2]; descriptor(opd,(const void*)worker); u64 id[12],v; for (u32 i=0;i<12;i++) CHECK(!sys_ppu_thread_create(id+i,opd,i,1000,16384,1,"pool"));
    lv2(141,2000,0,0,0,0,0); CHECK(!taken); // everybody waits for a block
    for (u32 i=0;i<3;i++) CHECK(!sys_mempool_free_block(pool,all[i]));
    CHECK((u32)sys_mempool_free_block(pool,chunk+sizeof chunk)==0x80010002u);
    for (u32 i=0;i<12;i++) CHECK(!lv2(44,id[i],(u64)&v,0,0,0,0));
    CHECK(taken==1800 && !clash && sys_mempool_get_count(pool)==3); sys_mempool_destroy(pool); CHECK(!sys_mempool_allocate_block(pool));
    struct { u32 id; char name[64]; } user; u32 list[16],count,current; char name[128]; u8 music[32];
    CHECK(!cellUserInfoGetStat(0,&user) && user.id==1 && user.name[0] && (u32)cellUserInfoGetStat(9,&user)==0x8002c304u && !cellUserInfoGetList(&count,list,&current) && count==1 && list[0]==1 && current==1);
    CHECK(!cellSysutilGetSystemParamString(0x113,name,128) && name[0] && (u32)cellSysutilGetSystemParamString(0x131,name,128)==0x8002b103u);
    CHECK(!cellSysutilGetBgmPlaybackStatus(music) && music[0]==1 && music[1]==1 && !cellSysutilEnableBgmPlayback() && !cellSysutilGetBgmPlaybackStatus(music) && music[0]==1 && !music[1]);
    _sys_printf("LIBRARIES 4 text forms, 1800 blocks by 12 threads, user %s",user.name);
    return 42;
}
