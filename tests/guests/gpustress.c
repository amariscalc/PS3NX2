// SPDX-License-Identifier: MIT
// GPUSTRESS: many small draws with state changes, large vertex batches, overdraw with blending and a target chain.
#include "tiles.h"
enum { CUBES=600, SIDE=48, MESH=ASSETS+0x20000, CHAIN=0xe00000, PIC=ASSETS+0x10000 };
static u32 strip;
int main(void) {
    CHECK(graphics_start()); tiles_start();
    { // cube and a dense wave
        float *v=(float*)local(ASSETS+0x1000); static const s32 axis[6][3]={{1,2,0},{2,1,0},{2,0,1},{0,2,1},{0,1,2},{1,0,2}}; static const float c[6][2]={{-1,-1},{1,-1},{1,1},{-1,-1},{1,1},{-1,1}};
        for (u32 f=0;f<6;f++) for (u32 i=0;i<6;i++) { float p[4]={0,0,0,1},n[4]={0,0,0,0}; p[axis[f][0]]=c[i][0]; p[axis[f][1]]=c[i][1]; p[axis[f][2]]=n[axis[f][2]]=f&1?1:-1; for (u32 k=0;k<4;k++) v[k]=p[k]; for (u32 k=0;k<4;k++) v[4+k]=n[k]; v+=8; }
        v=(float*)local(MESH); for (u32 z=0;z<SIDE;z++) for (u32 x=0;x<=SIDE;x++) for (u32 k=0;k<2;k++) { float a=(float)x/SIDE*2-1,b=(float)(z+k)/SIDE*2-1; *v++=a; *v++=.1f*sine(a*9)*cosine(b*7); *v++=b; *v++=1; *v++=.1f; *v++=.8f; *v++=.3f; *v++=0; ++strip; }
        u32 *t=(u32*)local(PIC); for (u32 i=0;i<64*64;i++) t[i]=0xff000000|((i%64)*4)<<16|((i/64)*4)<<8|((i%64^i/64)&8?200:60);
    }
    fp_begin(SHADERS); fp(FDP3,1,1,5,0,0,FI,FC,0); fp_const(.4f,.7f,-.6f,0); fp(FMAX,1,1,0,0,0,FT(1),SW(FC,0),0); fp_const(.2f,0,0,0); fp(FMUL,0,7,1,0,0,FI,SW(FT(1),0),0); fp(FMOV,0,8,0,0,1,FC,0,0); fp_const(1,1,1,1);
    fp_begin(SHADERS+0x400); fp(FTEX,1,15,4,0,0,FI,0,0); fp(FMUL,0,15,1,0,1,FI,FT(1),0);
    fp_begin(SHADERS+0x800); fp(FMOV,0,15,1,0,1,FI,0,0);
    u64 start=sys_time_get_system_time(); u32 draws=0;
    for (u32 frame=0;frame<60;frame++) {
        float time=(float)frame*.05f,proj[16],m[16],r[16]; perspective(proj,1.6f,16.f/9,.5f,60);
        frame_begin(0xff080d18); put1(0xa74,1); put1(0xa70,1); put1(0xa6c,0x201);
        vp_begin(); vp(VMAD,1,31,15,0,8,VI,VC,(XYZW<<8|2),0); // c8.xyz scale
        vp_begin(); vp(VMUL,0,31,15,0,8,VI,VC,0,0); vp(VADD,1,31,15,0,9,VT(0),0,VC,0); for (u32 i=0;i<4;i++) vp(VDP4,63,0,8>>i,0,i,VT(1),VC,0,0); for (u32 i=0;i<3;i++) vp(VDP3,63,8,8>>i,1,4+i,VI,VC,0,0); vp(VMOV,63,1,15,0,10,VC,0,0,1); vp_end(3,1|1<<15);
        identity(r); r[0]=cosine(time); r[2]=sine(time); r[8]=-sine(time); r[10]=cosine(time); identity(m); m[11]=-16; m[7]=-.5f; multiply(m,m,r); multiply(m,proj,m); constants(0,m,4); constants(4,r,3);
        fp_use(SHADERS,0x40); attribute(0,ASSETS+0x1000,32,4); attribute(1,ASSETS+0x1010,32,4);
        for (u32 i=0;i<CUBES;i++,draws++) { // each with its own constants and, every so often, other state
            float a=(float)i*.37f,q=(float)(i%30)*.3f+1,c[12]={.18f,.18f,.18f,1, q*cosine(a),(float)(i/30)*.55f-5,q*sine(a),0, .3f+.7f*(float)(i%7)/7,.4f+.6f*(float)(i%5)/5,.9f-.6f*(float)(i%3)/3,1};
            if (i%50==0) { put1(0x183c,i/50&1); put1(0x1830,0x405); put1(0x1834,0x901); }
            constants(8,c,3); draw(5,0,36);
        }
        put1(0x183c,0);
        { float c[12]={7,2,7,1, 0,-5.8f,0,0, .3f,.5f,.8f,1}; constants(8,c,3); } attribute(0,MESH,32,4); attribute(1,MESH+16,32,4); for (u32 z=0;z<SIDE;z++,draws++) draw(6,z*(SIDE+1)*2,(SIDE+1)*2);
        // Translucent layers over a chain of small targets
        put1(0xa74,0); attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4); tiles_program();
        for (u32 i=0;i<4;i++,draws++) { target(CHAIN+i*0x10000,128,128,512); fp_use(SHADERS+0x400,0x40); if (i) texture(0,CHAIN+(i-1)*0x10000,0xa5,128,128,512,3,2); else texture(0,PIC,0xa5,64,64,256,3,2); float c[24]={2,-2,0,0,-1,1,0,1, 1.1f,1.1f,0,0, -.05f,-.05f,0,1, 1,1,1,1, 0,0,0,0}; constants(0,c,6); draw(8,0,4); }
        target(back?COLOR1:COLOR0,GW,GH,GPITCH); put1(0x310,1); put1(0x314,0x03020302); put1(0x318,0x03030303); put1(0x320,0x80068006); texture(0,CHAIN+0x30000,0xa5,128,128,512,3,2);
        for (u32 i=0;i<10;i++,draws++) { float e[16]={1,1,0,0, 0,0,0,1, 1,1,1,.25f, 0,0,0,0}; tile(40+100*(float)i,60+20*sine(time+(float)i),260,260,e); }
        put1(0x310,0); show();
    }
    u32 us=(u32)(sys_time_get_system_time()-start);
    _sys_printf("GPUSTRESS %d draws, %d vertices a frame, %d us a frame",(int)draws,(int)(CUBES*36+strip+56),(int)(us/60));
    return 42;
}
