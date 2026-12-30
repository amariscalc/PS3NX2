// SPDX-License-Identifier: MIT
// RSX Shader Lab: a grid of fragment programs, a lit torus with depth, render to texture and alpha blending.
#include "gcm.h"
enum { PROGRAMS=8, SIDES=32, RINGS=24 };
static u32 torus_count;
static void programs(void) {
    #define PROGRAM(n) fp_begin(SHADERS+0x400*(n))
    PROGRAM(0); fp(FMOV,0,15,4,0,1,FI,0,0);                                                                                         // coordinates
    PROGRAM(1); fp(FMUL,1,3,4,0,0,FI,FC,0); fp_const(12,12,0,0); fp(FSIN,0,1,0,0,0,SW(FT(1),XXXX),0,0); fp(FCOS,0,2,0,0,0,SW(FT(1),YYYY),0,0); fp(FMAD,0,7,0,0,1,SW(FT(0),0x54),SW(FC,0),SW(FC,0)); fp_const(.5f,.5f,.5f,.5f); // waves
    PROGRAM(2); fp(FMUL,1,3,4,0,0,FI,FC,0); fp_const(6,6,0,0); fp(FFRC,1,3,0,0,0,FT(1),0,0); fp(FSLT,2,3,0,0,0,FT(1),FC,0); fp_const(.5f,.5f,0,0); fp(FDP2,0,15,0,0,1,FT(2),FC,0); fp_const(.7f,.3f,0,0); // checks
    PROGRAM(3); fp(FADD,1,3,4,0,0,FI,FC,0); fp_const(-.5f,-.5f,0,0); fp(FDP2,1,4,0,0,0,FT(1),FT(1),0); fp(FADD,1,8,0,0,1u<<8,SW(FT(1),ZZZZ),SW(FC,0),0); fp_const(-.2f,0,0,0);                                                  // disc: discard outside
        fp_cond(FKIL,0,15,0,4,WWWW,0,0,0); fp(FLRP,0,15,0,0,1,SW(FC,0xaa),FC,SW(FT(1),0xaa)); fp_const(1,.6f,.2f,1);
    PROGRAM(4); fp(FADD,1,3,4,0,0,FI,FC,0); fp_const(-.5f,-.5f,0,0); fp(FMOV,2,15,0,0,0,FC,0,0); fp_const(0,0,0,1);                                                       // a loop accumulates rings
        { u32 at=fp_words; fp_word(3u<<24|15u<<9); fp_word(7u<<18|0xe4u<<21); fp_word(1u<<31|6u<<2|1u<<19); fp_word(0); fp(FMUL,1,3,0,0,0,FT(1),FC,0); fp_const(1.35f,1.35f,0,0); fp(FDP2,3,1,0,0,0,FT(1),FT(1),0); fp(FFRC,3,1,0,0,0,FT(3),0,0);
          fp(FMAD,2,7,0,0,0,SW(FT(3),0),FC,FT(2)); fp_const(.08f,.12f,.17f,0); ((u32*)local(fp_at))[at+3]=swap(fp_words); }
        fp(FMOV,0,15,0,0,1u<<31|1,FT(2),0,0);
    PROGRAM(5); fp(FMOV,1,15,4,0,1u<<8,FI,0,0);                                                                                      // two branches
        { u32 at=fp_words; fp(FADD,1,1,4,0,1u<<8,FI,SW(FC,0),0); fp_const(-.5f,0,0,0); at=fp_words; fp_word(2u<<24|15u<<9); fp_word(4u<<18|0u<<21); fp_word(1u<<31); fp_word(0); fp(FMOV,0,15,0,0,0,FC,0,0); fp_const(.9f,.2f,.3f,1); ((u32*)local(fp_at))[at+2]=swap(1u<<31|fp_words); fp(FMOV,0,15,0,0,0,FC,0,0); fp_const(.2f,.4f,.9f,1); ((u32*)local(fp_at))[at+3]=swap(fp_words); }
        fp(FMOV,0,15,0,0,1,FT(0),0,0);
    PROGRAM(6); fp(FTEX,0,15,4,0,1,FI,0,0);                                                                                          // texture
    PROGRAM(7); fp(FNRM,1,7,4,0,0,FI,0,0); fp(FDP3,2,1,0,0,0,FT(1),FC,0); fp_const(.48f,.6f,.64f,0); fp(FMAX,2,1,0,0,0,FT(2),SW(FC,0),0); fp_const(.08f,0,0,0); fp(FPOW,2,2,0,0,0,SW(FT(2),0),SW(FC,0),0); fp_const(24,0,0,0); // lighting
        fp(FMAD,0,7,1,0,0,FI,SW(FT(2),0),SW(FT(2),YYYY)); fp(FMOV,0,8,0,0,1,FC,0,0); fp_const(1,1,1,1);
}
static void meshes(void) {
    float *v=(float*)local(ASSETS);
    static const float q[4][2]={{0,0},{1,0},{1,1},{0,1}};
    for (u32 i=0;i<4;i++) { *v++=q[i][0]; *v++=q[i][1]; *v++=0; *v++=1; *v++=q[i][0]; *v++=q[i][1]; *v++=0; *v++=1; }
    v=(float*)local(ASSETS+0x1000);
    for (u32 r=0;r<RINGS;r++) for (u32 s=0;s<=SIDES;s++) for (u32 k=0;k<2;k++) { // triangle strips
        float a=(float)((r+k)%RINGS)*6.2831853f/RINGS,b=(float)(s%SIDES)*6.2831853f/SIDES,x=cosine(b),y=sine(b);
        *v++=(1+.42f*x)*cosine(a); *v++=.42f*y; *v++=(1+.42f*x)*sine(a); *v++=1; *v++=x*cosine(a); *v++=y; *v++=x*sine(a); *v++=0; ++torus_count;
    }
}
static void quad(float x,float y,float w,float h) { float c[8]={w,h,1,1,x,y,0,0}; constants(0,c,2); draw(8,0,4); }
int main(void) {
    CHECK(graphics_start());
    programs(); meshes();
    enum { SIZE=256, OFFSCREEN=0xe00000 };
    for (u32 frame=0;frame<120;frame++) {
        float t=(float)frame*.05f;
        // The torus goes to a texture first
        target(OFFSCREEN,SIZE,SIZE,SIZE*4); clear(0xff102030);
        float p[16],m[16],n[16],r[16];
        identity(r); r[0]=cosine(t); r[2]=sine(t); r[8]=-sine(t); r[10]=cosine(t); identity(n); n[5]=.8f; n[6]=-.6f; n[9]=.6f; n[10]=.8f; multiply(r,n,r);
        identity(m); m[11]=-3.4f; multiply(m,m,r); perspective(p,1.9f,1,.5f,20); multiply(p,p,m);
        constants(0,p,4); constants(4,r,3);
        vp_begin(); for (u32 i=0;i<4;i++) vp(VDP4,63,0,8>>i,0,i,VI,VC,0,0);
        for (u32 i=0;i<3;i++) vp(VDP3,63,7,8>>i,1,4+i,VI,VC,0,0);
        { float c[4]={.9f,.55f,.25f,1}; constants(8,c,1); } vp(VMOV,63,1,15,0,8,VC,0,0,1); vp_end(3,1|1<<14);
        attribute(0,ASSETS+0x1000,32,4); attribute(1,ASSETS+0x1010,32,4); fp_use(SHADERS+0x400*7,0x40);
        put1(0xa74,1); put1(0xa70,1); put1(0xa6c,0x201);
        for (u32 i=0;i<RINGS;i++) draw(6,i*(SIDES+1)*2,(SIDES+1)*2);
        put1(0xa74,0);
        frame_begin(0xff0b1526);
        vp_begin(); vp(VMUL,0,31,15,0,0,VI,VC,0,0); vp(VADD,63,0,15,0,1,VT(0),0,VC,0); vp(VMOV,63,7,15,1,0,VI,0,0,1); vp_end(3,1<<14);
        attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4);
        texture(0,OFFSCREEN,0xa5,SIZE,SIZE,SIZE*4,3,2);
        for (u32 i=0;i<PROGRAMS-1;i++) { fp_use(SHADERS+0x400*i,0x40); quad(-.94f+.48f*(float)(i%4),.05f-.98f*(float)(i/4),.42f,.85f); }
        // A translucent copy moves over everything
        put1(0x310,1); put1(0x314,0x00010302); put1(0x318,0x00000303); put1(0x320,0x80068006); put1(0x31c,0);
        fp_use(SHADERS+0x400*2,0x40); quad(-.6f+.9f*sine(t*.5f),-.3f,.5f,.6f); put1(0x310,0);
        show();
    }
    _sys_printf("SHADER 8 programs, %d vertices, render to texture, 120 frames",(int)torus_count);
    return 42;
}
