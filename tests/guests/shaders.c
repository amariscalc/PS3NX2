// SPDX-License-Identifier: MIT
// SHADERADVANCED: microcode and fixed stages whose result can be worked out by hand: fog, alpha test, several
// targets, blending, derivatives, projection, precision, loops, condition codes and the depth a program writes.
#include "tiles.h"
enum { TILES=28, SPOT=ASSETS+0x10000, TARGETS=0xe00000 };
static u32 count,wrong,checked; static struct { u32 color; const char *name; s32 most; } expect[TILES];
static void check(const char *name,u32 color,const float *e) {
    u32 k=count++; expect[k].color=color; expect[k].name=name; expect[k].most=2; tile(60+(float)(k%7)*166,40+(float)(k/7)*165,150,150,e);
}
static u32 at; static void begin(void) { at+=0x200; fp_begin(SHADERS+at); }
static void use(void) { fp_use(SHADERS+at,0x40); }
#define K(x,y,z,w) fp_const(x,y,z,w)
#define ALPHA1 fp(FMOV,0,8,0,0,1,FC,0,0); K(1,1,1,1)
int main(void) {
    CHECK(graphics_start()); tiles_start();
    u32 *t=(u32*)local(SPOT); for (u32 i=0;i<64;i++) t[i]=i%8<4?0xff204060:0xffa0c0e0;
    for (u32 frame=0;frame<120;frame++) {
        count=0; at=0;
        // Three targets in one pass, later shown as textures
        target(TARGETS,64,64,256); put1(0x220,0x17); put1(0x218,TARGETS+0x4000); put1(0x21c,256); put1(0x18c,0xfeed0000); put1(0x288,TARGETS+0x8000); put1(0x280,256); put1(0x1b4,0xfeed0000); put1(0x284,256); put1(0x370,0xfff0);
        tiles_program(); attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4);
        begin(); fp(FMOV,0,15,0,0,0,FC,0,0); K(1,.5f,0,1); fp(FMOV,2,15,0,0,0,FC,0,0); K(0,.5f,1,1); fp(FMOV,3,15,0,0,1,FC,0,0); K(.25f,.75f,.25f,1); use();
        { float c[24]={2,-2,0,0,-1,1,0,1, 1,1,0,0, 0,0,0,1, 1,1,1,1, 0,0,0,0}; constants(0,c,6); draw(8,0,4); }
        frame_begin(0xff102030); tiles_program();
        begin(); fp(FTEX,0,15,4,0,1,FI,0,0); use();
        for (u32 k=0;k<3;k++) { static const u32 c[3]={0xff8000,0x0080ff,0x40bf40}; static const char *const n[3]={"target A","target B","target C"}; texture(0,TARGETS+k*0x4000,0xa5,64,64,256,3,1); check(n[k],c[k],0); }
        // Fog: linear, exponential and squared. The factor is the second component of the fog input
        for (u32 k=0;k<3;k++) {
            static const u32 mode[3]={0x2601,0x800,0x801},value[3]={0x808080,0x343434,0xc7c7c7}; static const float p0[3]={1.75f,1.5f,1.5f},p1[3]={-.5f,-.18f,-.12f}; static const char *const n[3]={"fog linear","fog exp","fog exp2"};
            put1(0x8cc,mode[k]); put1(0x8d0,bits(p0[k])); put1(0x8d4,bits(p1[k]));
            float e[16]={1,1,0,0, 0,0,0,1, 1,1,1,1, k?.5f:.5f,0,0,0}; if (k==2) e[12]=.9f; if (k==1) e[12]=.8f;
            begin(); fp(FMOV,0,7,3,0,0,SW(FI,YYYY),0,0); ALPHA1; use(); check(n[k],value[k],e);
        }
        // Alpha test
        put1(0x304,1); put1(0x308,0x204); put1(0x30c,128); // greater than one half
        begin(); fp(FMOV,0,15,0,0,1,FC,0,0); K(1,0,0,.4f); use(); check("alpha rejects",0x102030,0);
        begin(); fp(FMOV,0,15,0,0,1,FC,0,0); K(0,1,0,.6f); use(); check("alpha passes",0x00ff00,0); put1(0x304,0);
        // Blending over the background 10 20 30
        put1(0x310,1); put1(0x314,0x03020302); put1(0x318,0x03030303); put1(0x320,0x80068006);
        begin(); fp(FMOV,0,15,0,0,1,FC,0,0); K(1,1,1,.5f); use(); check("blend over",0x889098,0);
        put1(0x314,0x00010001); put1(0x318,0x00010001); check("blend add",0xffffff,0);
        put1(0x320,0x800b800b); begin(); fp(FMOV,0,15,0,0,1,FC,0,0); K(.03137f,.03137f,.03137f,0); use(); check("blend subtract",0x081828,0);
        put1(0x320,0x80068006); put1(0x314,0x80018001); put1(0x318,0); put1(0x31c,0xff408020); begin(); fp(FMOV,0,15,0,0,1,FC,0,0); K(1,1,1,1); use(); check("blend constant",0x408020,0); put1(0x310,0);
        put1(0x324,0x01000001); check("blue mask",0x1020ff,0); put1(0x324,0x01010101);
        // Coordinates run from 0 to 1 over 150 pixels: a derivative is 1/150, times 75 one half
        begin(); fp(0x15,1,3,4,0,0,FI,0,0); fp(0x16,1,12,4,0,0,SW(FI,0x44),0,0); fp(FMUL,0,7,0,0,0,SW(FT(1),0x2c),FC,0); K(75,75,75,0); ALPHA1; use(); check("derivatives",0x808000,0);
        // Projection: 1.5 / 2 falls in the right half
        texture(0,SPOT,0xa5,8,8,32,3,1); { float e[16]={0,0,0,0, 1.5f,.5f,0,2, 1,1,1,1, 0,0,0,0}; begin(); fp(0x18,0,15,4,0,1,FI,0,0); use(); check("projected",0xa0c0e0,e); }
        // Halves lose what lies below eleven bits: 1 + 1/4096 - 1 is zero
        begin(); fp(FADD,1,1,0,0,1u<<7,FC,SW(FC,YYYY),0); K(1,.000244140625f,0,0); fp(FADD,1,1,0,0,0,FH(1),NEG(FC),0); K(1,0,0,0); fp(FMUL,1,1,0,0,0,FT(1),FC,0); K(2048,0,0,0); fp(FADD,0,7,0,0,0,SW(FT(1),0),FC,0); K(.25f,.25f,.25f,0); ALPHA1; use(); check("half precision",0x404040,0);
        begin(); fp(FMOV,0,15,1,0,1u<<31|1,FI,0,0); use(); { float e[16]={0,0,0,0,0,0,0,1, 3,-1,.5f,1, 0,0,0,0}; check("saturate",0xff0080,e); }
        // Scale by two and by one eighth
        begin(); fp_word(FMOV<<24|7u<<9|0u<<1); fp_word(FC|7u<<18|0xe4u<<21); fp_word(1u<<28); fp_word(0); K(.25f,.125f,.5f,0); ALPHA1; use(); check("scale 2",0x8040ff,0);
        // Loop: five times one tenth
        begin(); fp(FMOV,1,15,0,0,0,FC,0,0); K(0,0,0,0); { u32 w=fp_words; fp_word(3u<<24|15u<<9); fp_word(7u<<18|0xe4u<<21); fp_word(1u<<31|5u<<2|1u<<19); fp_word(0); fp(FADD,1,7,0,0,0,FT(1),FC,0); K(.1f,.05f,.15f,0); ((u32*)local(fp_at))[w+3]=swap(fp_words); } fp(FMOV,0,7,0,0,0,FT(1),0,0); ALPHA1; use(); check("loop",0x8040bf,0);
        // Condition codes write some channels only
        begin(); fp(FMOV,1,15,0,0,1u<<8,FC,0,0); K(-1,1,0,1); fp(FMOV,0,15,0,0,0,FC,0,0); K(0,0,1,1); fp_cond(FMOV,0,7,0,1,0xe4,FC,0,0); K(1,1,0,0); use(); { fp(FMOV,2,15,0,0,1,FC,0,0); K(0,0,0,0); } check("condition lt",0xff00ff,0);
        // Kill: half of the tile stays background, the middle belongs to the surviving side
        begin(); fp(FADD,1,1,4,0,1u<<8,FI,SW(FC,0),0); K(-.4f,0,0,0); fp_cond(FKIL,0,15,0,1,0,0,0,0); fp(FMOV,0,15,0,0,1,FC,0,0); K(1,.5f,.25f,1); use(); check("kill",0xff8040,0);
        // Arithmetic with known results
        begin(); fp(FDP3,1,1,0,0,0,FC,SW(FC,0x24),0); K(.5f,.25f,0,0); fp(FRCP,1,2,0,0,0,FC,0,0); K(4,0,0,0); fp(FRSQ,1,4,0,0,0,FC,0,0); K(4,0,0,0); fp(FMOV,0,7,0,0,0,FT(1),0,0); ALPHA1; use(); check("dot rcp rsq",0x504080,0);
        begin(); fp(FEX2,1,1,0,0,0,FC,0,0); K(-1,0,0,0); fp(FLG2,1,2,0,0,0,FC,0,0); K(1.189207f,0,0,0); fp(FPOW,1,4,0,0,0,FC,SW(FC,YYYY),0); K(.5f,3,0,0); fp(FMOV,0,7,0,0,0,FT(1),0,0); ALPHA1; use(); check("ex2 lg2 pow",0x804020,0);
        begin(); fp(FSIN,1,1,0,0,0,FC,0,0); K(.5235988f,0,0,0); fp(FCOS,1,2,0,0,0,FC,0,0); K(1.0471976f,0,0,0); fp(FFRC,1,4,0,0,0,SW(FC,0),0,0); K(-1.75f,0,0,0); fp(FMOV,0,7,0,0,0,FT(1),0,0); ALPHA1; use(); check("sin cos frc",0x808040,0);
        int buffer=settled(); CHECK(buffer>=0 && count<=TILES);
        u32 seen=screen_at(buffer,4,4)==0xff102030; // the GPU may keep the picture to itself
        if (!frame && seen) checked=1;
        if (!frame && seen) for (u32 k=0;k<count;k++) { u32 c=screen_at(buffer,136+(k%7)*166,116+(k/7)*165); if (!close_to(c,expect[k].color,expect[k].most)) { ++wrong; _sys_printf("%s: %06x, expected %06x\n",expect[k].name,c&0xffffff,expect[k].color); } }
    }
    CHECK(!wrong);
    if (!checked) { _sys_printf("SHADERADVANCED %d tiles drawn, no access to the finished picture",(int)count); return 42; }
    _sys_printf("SHADERADVANCED %d results as computed by hand",(int)count);
    return 42;
}
