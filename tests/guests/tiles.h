// SPDX-License-Identifier: MIT
// Rectangles in pixels and reading the screen back, for the laboratories that check their own pictures.
#pragma once
#include "gcm.h"
extern u32 cellGcmGetControlRegister(void);
static u32 reference;
static void tiles_start(void) {
    float *v=(float*)local(ASSETS); static const float q[4][2]={{0,0},{1,0},{1,1},{0,1}};
    for (u32 i=0;i<4;i++) { *v++=q[i][0]; *v++=q[i][1]; *v++=0; *v++=1; *v++=q[i][0]; *v++=q[i][1]; *v++=0; *v++=1; }
}
static void tiles_program(void) { // position c0*v+c1, coordinates c2*v+c3, color c4, fog from c5
    vp_begin(); vp(VMUL,0,31,15,0,0,VI,VC,0,0); vp(VADD,63,0,15,0,1,VT(0),0,VC,0); vp(VMUL,1,31,15,1,2,VI,VC,0,0); vp(VADD,63,7,15,0,3,VT(1),0,VC,0);
    vp(VMOV,63,1,15,0,4,VC,0,0,0); vp(VMOV,63,5,8,0,5,VC,0,0,1); vp_end(3,1|1<<4|1<<14);
}
static void tile(float x,float y,float w,float h,const float *extra) { // extra: scale and offset of the coordinates, color, fog
    float c[24]={w/(GW/2),-h/(GH/2),0,0, x/(GW/2)-1,1-y/(GH/2),0,1, 1,1,0,0, 0,0,0,1, 1,1,1,1, 0,0,0,0};
    if (extra) for (u32 i=0;i<16;i++) c[8+i]=extra[i];
    constants(0,c,6); draw(8,0,4);
}
static int settled(void) { // shows the frame and waits until RSX has finished it. Returns the color buffer it drew
    u32 drawn=back?COLOR1:COLOR0; put1(0x50,++reference); show();
    volatile u32 *control=(volatile u32*)(u64)cellGcmGetControlRegister();
    for (u32 i=0;i<100000 && control[2]!=reference;i++) lv2(141,50,0,0,0,0,0);
    return control[2]==reference?(int)drawn:-1;
}
static u32 screen_at(int buffer,u32 x,u32 y) { return *(volatile u32*)local((u32)buffer+y*GPITCH+4*x); }
static int close_to(u32 a,u32 b,s32 most) { for (u32 i=0;i<24;i+=8) { s32 d=(s32)(a>>i&255)-(s32)(b>>i&255); if (d<-most || d>most) return 0; } return 1; }
