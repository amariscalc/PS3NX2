// SPDX-License-Identifier: MIT
// SPU Thread Group Lab: real SPU programs through the LV2 services.
#include "guest.h"
extern const u8 spu_lab[]; extern const u32 spu_lab_size;
extern s32 sys_spu_image_import(void *,const void *,u32),sys_spu_image_close(void *);
typedef struct { u32 type,entry,segments,count; } Image;
typedef struct { u32 size,name,type,container; } GroupAttr;
typedef struct { u32 name,length,option; } ThreadAttr;
typedef struct { u64 a,b,c,d; } Args;
static Image image,direct;
static u8 data[0x9000] ALIGN(128);
static u32 counter[32] ALIGN(128);
static const char name[]="CellLab";
static u32 group,threads[6];
static int make(u32 n,u32 mode,u32 ea,u64 extra,const Image *img) {
    GroupAttr ga={sizeof name,EA(name),0,0}; ThreadAttr ta={EA(name),sizeof name,0};
    CHECK(!lv2(170,(u64)&group,n,100,(u64)&ga,0,0));
    for (u32 i=0;i<n;i++) { Args a={mode,ea,i,extra}; CHECK(!lv2(172,(u64)(threads+i),group,i,(u64)img,(u64)&ta,(u64)&a)); }
    return 0;
}
static int finish(u32 *cause,u32 *status) {
    CHECK(!lv2(178,group,(u64)cause,(u64)status,0,0,0));
    return 0;
}
static u32 exit_of(u32 i) { u32 v=0; return lv2(165,threads[i],(u64)&v,0,0,0,0)?0xdead:v; }
static int vectors(const Image *img) {
    u32 cause,status,seed=11,expect[4]={0};
    for (u32 i=0;i<4096;i++) { u32 v=seed=seed*1664525u+1013904223u; ((u32*)data)[i]=v; expect[i/1024]+=v; }
    int rc=make(4,1,EA(data),0,img); if (rc) return rc;
    CHECK(!lv2(173,group,0,0,0,0,0)); rc=finish(&cause,&status); if (rc) return rc;
    CHECK(cause==2);
    for (u32 i=0;i<4;i++) CHECK(exit_of(i)==expect[i] && ((u32*)(data+0x8000))[4*i]==expect[i]);
    CHECK(!lv2(173,group,0,0,0,0,0) && (u32)lv2(171,group,0,0,0,0,0)==0x8001000au); // restarts, busy while running
    rc=finish(&cause,&status); if (rc) return rc;
    CHECK(exit_of(3)==expect[3] && !lv2(171,group,0,0,0,0,0) && (u32)lv2(173,group,0,0,0,0,0)==0x80010005u);
    return 0;
}
static int atomics(void) {
    u32 cause,status;
    counter[0]=0; counter[1]=77;
    int rc=make(5,2,EA(counter),200,&image); if (rc) return rc;
    CHECK(!lv2(173,group,0,0,0,0,0));
    for (u32 i=0;i<300;i++) { // the PPU contends with lwarx/stwcx.
        u32 t; __asm__ volatile("1: lwarx %0,0,%1\n addi %0,%0,1\n stwcx. %0,0,%1\n bne- 1b":"=&b"(t):"b"(counter):"cr0","memory");
    }
    rc=finish(&cause,&status); if (rc) return rc;
    if (counter[0]!=1300) _sys_printf("counter=%d\n",(int)counter[0]);
    CHECK(counter[0]==1300 && counter[1]==77 && exit_of(4)==7 && !lv2(171,group,0,0,0,0,0));
    return 0;
}
static int events(void) {
    static u32 spu_queue_attr[4]={1,2,0,0},ppu_queue_attr[4]={1,1,0,0};
    u32 in,out,port,cause,status; u64 e[4];
    CHECK(!lv2(128,(u64)&in,(u64)spu_queue_attr,0,8,0,0) && !lv2(128,(u64)&out,(u64)ppu_queue_attr,0,8,0,0));
    int rc=make(1,3,0,5,&image); if (rc) return rc;
    CHECK(!lv2(193,threads[0],in,5,0,0,0) && !lv2(191,threads[0],out,1,9,0,0) && (u32)lv2(191,threads[0],out,1,9,0,0)==0x80010015u);
    CHECK((u32)lv2(193,threads[0],out,6,0,0,0)==0x80010002u); // a PPU queue cannot be bound
    CHECK(!lv2(134,(u64)&port,1,0,0,0,0) && !lv2(136,port,in,0,0,0,0) && !lv2(173,group,0,0,0,0,0));
    for (u32 i=0;i<5;i++) {
        CHECK(!lv2(138,port,i,100*i,1000,0,0) && !queue_receive(out,e,1000000));
        CHECK(e[0]==0xffffffff53505501ull && e[1]==threads[0] && e[2]==((u64)9<<32|0x123) && e[3]==1000+101*i);
    }
    rc=finish(&cause,&status); if (rc) return rc;
    CHECK(cause==2 && exit_of(0)==11 && !lv2(171,group,0,0,0,0,0) && !lv2(137,port,0,0,0,0,0) && !lv2(135,port,0,0,0,0,0));
    CHECK(!lv2(129,in,0,0,0,0,0) && !lv2(129,out,0,0,0,0,0));
    return 0;
}
static int control(void) {
    u32 cause,status,v; u64 ls;
    int rc=make(4,4,0,25,&image); if (rc) return rc; // token ring over sndsig
    CHECK(!lv2(173,group,0,0,0,0,0)); rc=finish(&cause,&status); if (rc) return rc;
    CHECK(cause==2 && exit_of(0)==101 && !lv2(171,group,0,0,0,0,0));
    rc=make(1,5,0,100,&image); if (rc) return rc;
    CHECK(!lv2(173,group,0,0,0,0,0)); rc=finish(&cause,&status); if (rc) return rc;
    CHECK(exit_of(0)==10000 && !lv2(171,group,0,0,0,0,0));
    for (u32 i=0;i<32;i++) *(u32*)(data+256*i)=i*i;
    rc=make(1,6,EA(data),32,&image); if (rc) return rc;
    CHECK(!lv2(173,group,0,0,0,0,0)); rc=finish(&cause,&status); if (rc) return rc;
    CHECK(exit_of(0)==10416 && !lv2(171,group,0,0,0,0,0));
    rc=make(2,7,0,0,&image); if (rc) return rc; // endless loop: suspend, poke, terminate
    CHECK(!lv2(173,group,0,0,0,0,0) && (u32)lv2(173,group,0,0,0,0,0)==0x8001000fu && !lv2(174,group,0,0,0,0,0) && !lv2(175,group,0,0,0,0,0));
    CHECK(!lv2(181,threads[1],0x3f000,0x1122334455667788ull,8,0,0) && !lv2(182,threads[1],0x3f004,(u64)&ls,4,0,0) && ls==0x55667788);
    CHECK((u32)lv2(182,threads[1],0x3f001,(u64)&ls,4,0,0)==0x80010002u && !lv2(180,group,(u64)&v,0,0,0,0) && v==100 && !lv2(179,group,50,0,0,0,0));
    CHECK(!lv2(177,group,1234,0,0,0,0)); rc=finish(&cause,&status); if (rc) return rc;
    CHECK(cause==4 && status==1234 && (u32)lv2(165,threads[0],(u64)&v,0,0,0,0)==0x8001000fu && !lv2(171,group,0,0,0,0,0));
    return 0;
}
int main(void) {
    int rc;
    CHECK(!lv2(169,6,0,0,0,0,0));
    CHECK((u32)lv2(157,(u64)&image,(u64)data,64,0,0,0)==0x80010007u);        // not an SPU program
    CHECK(!sys_spu_image_import(&image,spu_lab,0) && image.type==1 && image.count==1);
    if ((rc=vectors(&image))) return rc;
    CHECK(!sys_spu_image_import(&direct,spu_lab,1) && !direct.type && direct.segments);
    if ((rc=vectors(&direct)) || (rc=atomics()) || (rc=events()) || (rc=control())) return rc;
    CHECK(!sys_spu_image_close(&image) && !sys_spu_image_close(&direct) && (u32)lv2(158,(u64)&image,0,0,0,0,0)==0x80010005u);
    _sys_printf("CELL thread groups, DMA, lists, atomics, events, signals\n");
    return 42;
}
