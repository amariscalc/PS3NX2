// SPDX-License-Identifier: MIT
// SPUPARALLEL and DMATEST: one SPU program shared by a varying number of threads.
// The rows of a fractal are handed out by an atomic counter, so the image must not depend on who drew what.
#ifndef TRANSFERS
#include "tiles.h"
#else
#include "guest.h"
#endif
extern const u8 crunch[];
extern s32 sys_spu_image_import(void *,const void *,u32),sys_spu_image_close(void *);
static struct { u32 type,entry,segments,count; } image;
static const char name[]="Crunch";
static u32 group,threads[6];
static int run(u32 n,u32 mode,u32 ea,const u32 *extra,u32 *out) {
    struct { u32 size,name,type,container; } ga={sizeof name,EA(name),0,0}; struct { u32 name,length,option; } ta={EA(name),sizeof name,0};
    CHECK(!lv2(170,(u64)&group,n,100,(u64)&ga,0,0));
    for (u32 i=0;i<n;i++) { struct { u64 a,b,c,d; } a={mode,ea,i,extra?extra[i]:0}; CHECK(!lv2(172,(u64)(threads+i),group,i,(u64)&image,(u64)&ta,(u64)&a)); }
    u32 cause,status; CHECK(!lv2(173,group,0,0,0,0,0) && !lv2(178,group,(u64)&cause,(u64)&status,0,0,0) && cause==2);
    for (u32 i=0;i<n;i++) CHECK(!lv2(165,threads[i],(u64)(out+i),0,0,0,0));
    CHECK(!lv2(171,group,0,0,0,0,0));
    return 0;
}
#ifdef TRANSFERS
static u32 source[16384] ALIGN(16384),target[6][4096] ALIGN(16384);
int main(void) {
    CHECK(!lv2(169,6,0,0,0,0,0) && !sys_spu_image_import(&image,crunch,1));
    u32 seed=7; for (u32 i=0;i<16384;i++) source[i]=seed=seed*1664525u+1013904223u;
    for (u32 round=0;round<20;round++) {
        u32 out[6],extra[6],n=round%6+1; for (u32 i=0;i<6;i++) { extra[i]=EA(target[i]); _sys_memset(target[i],0,16384); }
        source[round]^=round;
        int rc=run(n,2,EA(source)+1024*round,extra,out); if (rc) return rc;
        const u32 *from=source+256*round; u32 sum[4]={0};
        for (u32 i=0;i<4096;i++) sum[i&3]+=from[i];
        for (u32 i=0;i<768;i++) sum[i&3]-=from[i];
        u32 small[4]={from[0]&0x00ffffff,from[1],from[2],from[3]}; for (u32 i=0;i<4;i++) sum[i]^=small[i];
        u32 expect=sum[0]+sum[1]+sum[2]+sum[3];
        for (u32 i=0;i<n;i++) { if (out[i]!=expect) _sys_printf("SPU %d of %d: %08x, expected %08x\n",(int)i,(int)n,out[i],expect); CHECK(out[i]==expect); for (u32 k=0;k<4096;k++) CHECK(target[i][k]==from[k]); }
    }
    CHECK(!sys_spu_image_close(&image));
    _sys_printf("DMATEST 66 programs: 16 tags at once, fence, barrier, 1 to 8 bytes, lists with a stall");
    return 42;
}
#else
enum { ROWS=128, POINTS=256, PICTURE=ASSETS+0x10000 };
static u32 pixels[ROWS*POINTS] ALIGN(128),job[32] ALIGN(128);
static u32 hash(void) { u32 h=2166136261u; for (u32 i=0;i<ROWS*POINTS;i++) h=(h^pixels[i])*16777619u; return h; }
static void bar(u32 x,u32 y,u32 w,u32 h,u32 color) { if (!w) return; put1(0x8c0,w<<16|x); put1(0x8c4,h<<16|y); put1(0x1d90,color); put1(0x1d94,0xf0); put1(0x8c0,GW<<16); put1(0x8c4,GH<<16); }
static void screen(void) { // one textured rectangle
    float *v=(float*)local(ASSETS); static const float q[4][4]={{-.8f,-.6f,0,1},{.8f,-.6f,1,1},{.8f,.9f,1,0},{-.8f,.9f,0,0}};
    for (u32 i=0;i<4;i++) { *v++=q[i][0]; *v++=q[i][1]; *v++=0; *v++=1; *v++=q[i][2]; *v++=q[i][3]; *v++=0; *v++=1; }
    fp_begin(SHADERS); fp(FTEX,0,15,4,0,1,FI,0,0);
    vp_begin(); vp(VMOV,63,0,15,0,0,VI,0,0,0); vp(VMOV,63,7,15,1,0,VI,0,0,1); vp_end(3,1<<14);
}
int main(void) {
    CHECK(graphics_start() && !lv2(169,6,0,0,0,0,0) && !sys_spu_image_import(&image,crunch,1));
    screen();
    u32 first=0,took[7]={0};
    for (u32 n=1;n<=6;n++) {
        u32 out[6],total=0; _sys_memset(pixels,0,sizeof pixels);
        job[0]=0; job[1]=ROWS; job[2]=EA(pixels); job[3]=POINTS;
        u64 start=sys_time_get_system_time(); int rc=run(n,1,EA(job),0,out); if (rc) return rc;
        took[n]=(u32)(sys_time_get_system_time()-start);
        for (u32 i=0;i<n;i++) total+=out[i];
        u32 h=hash(); if (n==1) first=h;
        CHECK(total==ROWS && job[0]==ROWS+n && h==first);
        // The picture on the screen, bars show the rows of every SPU
        u32 *t=(u32*)local(PICTURE+n*0x20000);
        for (u32 i=0;i<ROWS*POINTS;i++) { u32 v=pixels[i]; t[i]=v>=48?0xff10182c:0xff000000|(v*5)<<16|(40+v*4)<<8|(90+v*3); }
        for (u32 again=0;again<20;again++) {
            frame_begin(0xff0b1326);
            texture(0,PICTURE+n*0x20000,0xa5,POINTS,ROWS,POINTS*4,3,2); fp_use(SHADERS,0x40);
            attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4); draw(8,0,4);
            for (u32 i=0;i<n;i++) bar(128,610+16*i,out[i]*8,12,0xff68e2ff);
            if (again<19) show(); else CHECK(settled()>=0); // the next measurement starts with an idle RSX
        }
    }
    if (first!=0x2b8b4331u) _sys_printf("hash %08x\n",first);
    CHECK(first==0x2b8b4331u);
    CHECK(!sys_spu_image_close(&image));
    _sys_printf("SPUPARALLEL %d rows by 1 to 6 SPUs, hash %08x, us by number of SPUs: %d %d %d %d %d %d",ROWS,first,(int)took[1],(int)took[2],(int)took[3],(int)took[4],(int)took[5],(int)took[6]);
    return 42;
}
#endif
