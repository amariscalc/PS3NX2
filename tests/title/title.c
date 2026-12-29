// SPDX-License-Identifier: MIT
// Freestanding PS3-style program. Exercises the startup path, runtime library,
// threads, LV2 objects, file access and module loading, then exits with 42.
#include "kernels.h"
typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32;
#define EA(p) ((u32)(u64)(p))
#define CHECK(id,cond) do { if (!(cond)) { _sys_printf("FAIL %d line %d\n",(int)(id),__LINE__); return (id); } } while (0)
extern int _sys_printf(const char *,...),_sys_snprintf(char *,u32,const char *,...);
extern u64 sys_time_get_system_time(void);
extern u32 _sys_malloc(u32),_sys_memalign(u32,u32),_sys_strlen(const char *);
extern s32 _sys_free(u32),_sys_strcmp(const char *,const char *),_sys_strncmp(const char *,const char *,u32);
extern u32 _sys_strcpy(char *,const char *),_sys_strncpy(char *,const char *,u32),_sys_strcat(char *,const char *),_sys_strchr(const char *,int);
extern u32 _sys_memset(void *,int,u32),_sys_memcpy(void *,const void *,u32); extern s32 _sys_memcmp(const void *,const void *,u32);
extern s32 sys_lwmutex_create(void *,void *),sys_lwmutex_destroy(void *),sys_lwmutex_lock(void *,u64),sys_lwmutex_trylock(void *),sys_lwmutex_unlock(void *);
extern s32 sys_lwcond_create(void *,void *,void *),sys_lwcond_wait(void *,u64),sys_lwcond_signal(void *),sys_lwcond_signal_all(void *),sys_lwcond_destroy(void *);
extern s32 sys_ppu_thread_create(u64 *,void *,u64,s32,u32,u64,const char *),sys_ppu_thread_get_id(u64 *); extern void sys_ppu_thread_exit(u64),sys_ppu_thread_once(s32 *,void *);
extern s32 sys_prx_load_module(const char *,u64,void *),sys_prx_start_module(u32,u32,void *,s32 *,u64,void *),sys_prx_stop_module(u32,u32,void *,s32 *,u64,void *),sys_prx_unload_module(u32,u64,void *);
extern s32 cellSysmoduleLoadModule(u32),cellSysmoduleIsLoaded(u32),cellSysutilGetSystemParamInt(s32,s32 *),cellVideoOutGetResolution(u32,void *),cellVideoOutGetState(u32,u32,void *);
extern s32 cellFsOpen(const char *,s32,s32 *,void *,u64),cellFsRead(s32,void *,u64,u64 *),cellFsClose(s32),cellFsOpendir(const char *,s32 *),cellFsReaddir(s32,void *,u64 *),cellFsClosedir(s32);
extern u64 module_mix(u64,u64); extern u32 module_counter_ref; // patched by a variable import
static u64 lv2(u64 id,u64 a,u64 b,u64 c,u64 d,u64 e) {
    register u64 r11 __asm__("r11")=id; register u64 r3 __asm__("r3")=a; register u64 r4 __asm__("r4")=b;
    register u64 r5 __asm__("r5")=c; register u64 r6 __asm__("r6")=d; register u64 r7 __asm__("r7")=e;
    __asm__ volatile("sc":"+r"(r11),"+r"(r3),"+r"(r4),"+r"(r5),"+r"(r6),"+r"(r7)::"r0","r8","r9","r10","r12","ctr","lr","cr0","cr1","cr5","cr6","cr7","xer","memory");
    return r3;
}
static u64 event[4];
static u64 receive(u32 queue,u64 timeout) {
    register u64 r11 __asm__("r11")=130; register u64 r3 __asm__("r3")=queue; register u64 r4 __asm__("r4")=0;
    register u64 r5 __asm__("r5")=timeout; register u64 r6 __asm__("r6"); register u64 r7 __asm__("r7");
    __asm__ volatile("sc":"+r"(r11),"+r"(r3),"+r"(r4),"+r"(r5),"=r"(r6),"=r"(r7)::"r0","r8","r9","r10","r12","ctr","lr","cr0","cr1","cr5","cr6","cr7","xer","memory");
    event[0]=r4; event[1]=r5; event[2]=r6; event[3]=r7;
    return r3;
}
__thread u32 tls_value=73; __thread u32 tls_zero;
extern u32 worker_descriptor[2],once_descriptor[2];
static u32 mutex[6],cond[2]; static u32 lw_attr[4]={2,16,0,0},cond_attr[2]; // priority, recursive
static volatile u32 turn,total,isolated,once_runs; static s32 once_control;
void once_body(void) { lv2(43,0,0,0,0,0); ++once_runs; }
void worker_body(u64 index) {
    if (tls_value==73 && !tls_zero) ++isolated;
    tls_value=(u32)index; tls_zero=(u32)index*3;
    sys_ppu_thread_once(&once_control,once_descriptor);
    for (u32 i=0;i<20;i++) {
        sys_lwmutex_lock(mutex,0);
        sys_lwmutex_lock(mutex,0); // recursive
        while (turn%4!=index) sys_lwcond_wait(cond,0);
        ++turn; total+=(u32)index+1;
        sys_lwcond_signal_all(cond);
        sys_lwmutex_unlock(mutex);
        sys_lwmutex_unlock(mutex);
    }
    sys_ppu_thread_exit(tls_value*100+tls_zero);
}
static int check_heap(void) {
    static u32 block[200],size[200]; u32 seed=3;
    for (int round=0;round<600;round++) {
        u32 i=lcg(&seed)%200;
        if (block[i]) {
            const uint8_t *p=(const uint8_t *)(u64)block[i];
            for (u32 k=0;k<size[i];k+=37) CHECK(10,p[k]==(uint8_t)(i+1));
            CHECK(11,!_sys_free(block[i])); block[i]=0;
        } else {
            size[i]=1+lcg(&seed)%30000;
            block[i]=round&1?_sys_malloc(size[i]):_sys_memalign(128,size[i]);
            CHECK(12,block[i] && !(block[i]&(round&1?15:127)));
            _sys_memset((void *)(u64)block[i],(int)i+1,size[i]);
        }
    }
    for (int i=0;i<200;i++) if (block[i]) CHECK(13,!_sys_free(block[i]));
    return _sys_free(0x20000010)==0?14:0;
}
static int check_text(void) {
    char a[128],b[32];
    int n=_sys_snprintf(a,sizeof a,"%d|%5.2f|%-6s|%08x|%lld|%c%%|%u|%.3e",-42,3.14159,"ab",0xbeefu,-5000000000ll,'Z',4000000000u,12345.678);
    CHECK(20,!_sys_strcmp(a,"-42| 3.14|ab    |0000beef|-5000000000|Z%|4000000000|1.235e+04"));
    CHECK(21,n==(int)_sys_strlen(a) && _sys_snprintf(b,8,"%s","truncated")==9 && !_sys_strcmp(b,"truncat"));
    _sys_strcpy(b,"abc"); _sys_strcat(b,"def");
    CHECK(22,!_sys_strcmp(b,"abcdef") && _sys_strcmp(b,"abd")<0 && !_sys_strncmp(b,"abcxyz",3) && _sys_strchr(b,'d')==EA(b)+3 && !_sys_strchr(b,'q'));
    _sys_memset(a,1,16); _sys_strncpy(a,"hi",8);
    CHECK(23,a[2]==0 && a[7]==0 && a[8]==1 && _sys_memcmp(a,b,2)!=0);
    return 0;
}
static int check_threads(void) {
    u64 id[4],self,value;
    CHECK(30,!sys_lwmutex_create(mutex,lw_attr) && !sys_lwcond_create(cond,mutex,cond_attr) && mutex[0]==0xffffffffu);
    CHECK(31,!sys_ppu_thread_get_id(&self) && self);
    for (u64 i=0;i<4;i++) CHECK(32,!sys_ppu_thread_create(id+i,worker_descriptor,i,1000+(s32)i,0x4000,1,"worker"));
    for (u64 i=0;i<4;i++) { CHECK(33,!lv2(44,id[i],(u64)&value,0,0,0)); CHECK(34,value==i*103); }
    CHECK(35,total==200 && turn==80 && isolated==4 && once_runs==1 && once_control==1 && tls_value==73);
    CHECK(36,!sys_lwmutex_lock(mutex,0));
    u64 before=sys_time_get_system_time();
    CHECK(37,(u32)sys_lwcond_wait(cond,5000)==0x8001000bu && sys_time_get_system_time()-before>=5000 && mutex[0]==(u32)self);
    CHECK(38,!sys_lwmutex_unlock(mutex) && (u32)sys_lwmutex_unlock(mutex)==0x80010009u && !sys_lwcond_destroy(cond) && !sys_lwmutex_destroy(mutex));
    return 0;
}
static int check_lv2(void) {
    static u32 queue_attr[4]={1,1},rw_attr[8]={1,0x200},m_attr[10]={2,16,0x200},c_attr[6]={0x200};
    u32 queue,timer,lock,m,cv,address,box,info[2]; u64 page[3];
    CHECK(40,!lv2(128,(u64)&queue,(u64)queue_attr,0,16,0) && !lv2(70,(u64)&timer,0,0,0,0));
    CHECK(41,(u32)lv2(73,timer,0,1000,0,0)==0x80010016u && !lv2(75,timer,queue,0,7,8) && !lv2(73,timer,0,1000,0,0));
    u64 first=0;
    for (int i=0;i<3;i++) { CHECK(42,!receive(queue,1000000)); CHECK(43,event[1]==7 && event[2]==8 && (!i || event[3]==first+1000)); first=event[3]; }
    CHECK(44,!lv2(74,timer,0,0,0,0) && !lv2(76,timer,0,0,0,0) && !lv2(71,timer,0,0,0,0) && !lv2(133,queue,0,0,0,0));
    CHECK(45,(u32)receive(queue,500)==0x8001000bu && !lv2(129,queue,0,0,0,0));
    CHECK(46,!lv2(120,(u64)&lock,(u64)rw_attr,0,0,0) && !lv2(122,lock,0,0,0,0) && !lv2(123,lock,0,0,0,0) && (u32)lv2(126,lock,0,0,0,0)==0x8001000au);
    CHECK(47,!lv2(124,lock,0,0,0,0) && !lv2(124,lock,0,0,0,0) && !lv2(125,lock,0,0,0,0) && (u32)lv2(123,lock,0,0,0,0)==0x80010008u && !lv2(127,lock,0,0,0,0) && !lv2(121,lock,0,0,0,0));
    CHECK(48,!lv2(100,(u64)&m,(u64)m_attr,0,0,0) && !lv2(105,(u64)&cv,m,(u64)c_attr,0,0) && (u32)lv2(107,cv,100,0,0,0)==0x80010009u);
    CHECK(49,!lv2(102,m,0,0,0,0) && (u32)lv2(107,cv,100,0,0,0)==0x8001000bu && !lv2(104,m,0,0,0,0) && (u32)lv2(101,m,0,0,0,0)==0x80010009u && !lv2(106,cv,0,0,0,0) && !lv2(101,m,0,0,0,0));
    CHECK(50,!lv2(348,0x200000,0x400,(u64)&address,0,0) && !(address&0xfffff) && address>=0x20000000u);
    *(volatile u32 *)(u64)(address+0x1ffffc)=5;
    CHECK(51,!lv2(351,address,(u64)page,0,0,0) && page[0]==0x40000 && (u32)(page[2]>>32)==0x10000 && !lv2(349,address,0,0,0,0) && lv2(349,address,0,0,0,0));
    CHECK(52,!lv2(341,(u64)&box,0x300000,0,0,0) && !lv2(350,0x100000,box,0x400,(u64)&address,0) && !lv2(343,(u64)info,box,0,0,0));
    CHECK(53,info[0]==0x300000 && info[1]==0x200000 && (u32)lv2(342,box,0,0,0,0)==0x8001000au && !lv2(349,address,0,0,0,0) && !lv2(342,box,0,0,0,0));
    u32 area,shared;
    CHECK(54,!lv2(330,0x10000000,0x400,0x10000000,(u64)&area,0) && !lv2(332,0,0x100000,0x400,(u64)&shared,0) && !lv2(337,area,shared,0x40000,(u64)&address,0));
    *(volatile u32 *)(u64)address=9;
    CHECK(55,(u32)lv2(331,area,0,0,0,0)==0x8001000au && !lv2(335,address,(u64)&shared,0,0,0) && !lv2(329,shared,0,0,0,0) && !lv2(331,area,0,0,0,0));
    return 0;
}
static int check_files(void) {
    s32 fd; u64 n; char data[32]; uint8_t entry[258]; int found=0;
    CHECK(60,!cellFsOpendir("/app_home//",&fd));
    while (!cellFsReaddir(fd,entry,&n) && n) if (entry[0]==2 && !_sys_strcmp((char *)entry+2,"DATA.BIN")) found=1;
    CHECK(61,found && !cellFsClosedir(fd) && !cellFsOpen("/dev_bdvd/PS3_GAME/USRDIR/DATA.BIN",0,&fd,0,0));
    CHECK(62,!cellFsRead(fd,data,32,&n) && n==8 && !_sys_memcmp(data,"PS3NX2!\n",8) && !cellFsClose(fd));
    CHECK(63,(u32)cellFsOpen("/dev_bdvd/PS3_GAME/USRDIR/NONE",0,&fd,0,0)==0x80010006u);
    return 0;
}
static int check_modules(void) {
    s32 result=-1;
    u32 argument=5;
    CHECK(70,(u32)sys_prx_load_module("/app_home/MISSING.PRX",0,0)==0x80010006u);
    s32 id=sys_prx_load_module("/app_home/MODULE.PRX",0,0);
    CHECK(71,id>0 && !sys_prx_start_module((u32)id,4,&argument,&result,0,0) && result==0);
    CHECK(72,(u32)sys_prx_start_module((u32)id,0,0,&result,0,0)==0x80011133u);
    // module_start stored args+*argp. The table lookup goes through relocated pointers.
    CHECK(73,module_mix(1000,2)==1000+2+30+9);
    CHECK(74,module_counter_ref && *(u32 *)(u64)module_counter_ref==10);
    CHECK(75,(u32)sys_prx_unload_module((u32)id,0,0)==0x80011138u && !sys_prx_stop_module((u32)id,0,0,&result,0,0) && result==7 && !sys_prx_unload_module((u32)id,0,0));
    return 0;
}
static int check_system(void) {
    s32 value; uint16_t size[2]; uint8_t state[16];
    CHECK(80,!cellSysmoduleLoadModule(0x10) && !cellSysmoduleIsLoaded(0x10) && (u32)cellSysmoduleIsLoaded(0x11)==0x80012003u);
    CHECK(81,!cellSysutilGetSystemParamInt(0x111,&value) && value==1 && (u32)cellSysutilGetSystemParamInt(0x7777,&value)==0x8002b102u);
    CHECK(82,!cellVideoOutGetState(0,0,state) && !cellVideoOutGetResolution(state[8],size) && size[0]==1280 && size[1]==720);
    return 0;
}
int main(int argc,char **argv) {
    int rc;
    u64 *args=(u64 *)argv;
    CHECK(1,argc==1 && !_sys_strncmp((char *)args[0],"/dev_bdvd/PS3_GAME/USRDIR/",26) && !args[1]);
    CHECK(2,tls_value==73 && !tls_zero);
    if ((rc=check_heap()) || (rc=check_text()) || (rc=check_threads()) || (rc=check_lv2()) || (rc=check_files()) ||
        (rc=check_modules()) || (rc=check_system())) return rc;
    _sys_printf("KERNELS %016llx\n",(unsigned long long)kernels());
    return 42;
}
