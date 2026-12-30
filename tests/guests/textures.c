// SPDX-License-Identifier: MIT
// TEXTURELAB: storage formats, layouts, wrapping, filtering, mipmaps, cube maps and remapping. The program knows
// the color every tile must have, reads the screen back and compares.
#include "tiles.h"
enum { TEX=ASSETS+0x10000, SPACE=0x4000 };
static u32 count,wrong,checked; static struct { u32 color; const char *name; } expect[40];
static void load(u32 unit,u32 slot,u32 format,u32 dimension,u32 cube,u32 levels,u32 w,u32 h,u32 depth,u32 pitch,u32 wrap,u32 filter,u32 remap,u32 lod) {
    u32 v[8]={TEX+slot*SPACE,1|cube<<2|1<<3|dimension<<4|format<<8|levels<<16,wrap|wrap<<8|wrap<<16,1u<<31|lod<<19|0xfffu<<7,remap,filter<<16|(filter>2?2:filter)<<24,w<<16|h,0xff204060}; putn(0x1a00+32*unit,v,8); put1(0x1840+4*unit,depth<<20|pitch);
}
static u8 *data(u32 slot) { return local(TEX+slot*SPACE); }
static void check(const char *name,u32 color,float u,float v,float w) { // the whole tile samples one point
    float e[16]={0,0,0,0, u,v,w,1, 1,1,1,1, 0,0,0,0}; u32 k=count++; expect[k].color=color; expect[k].name=name;
    tile(80+(float)(k%8)*142,60+(float)(k/8)*152,120,130,e);
}
static u32 morton(u32 x,u32 y) { u32 r=0; for (u32 i=0;i<8;i++) r|=(x>>i&1)<<2*i|(y>>i&1)<<(2*i+1); return r; }
int main(void) {
    CHECK(graphics_start()); tiles_start();
    fp_begin(SHADERS); fp(FTEX,0,15,4,0,1,FI,0,0);
    // 8x8 pictures whose texel (5,2) is known and all others differ
    u16 *h; u32 *t;
    #define AT (2*8+5)
    h=(u16*)data(0); for (u32 i=0;i<64;i++) h[i]=0x1234; h[AT]=0xf81f;                        // R5G6B5
    h=(u16*)data(1); for (u32 i=0;i<64;i++) h[i]=0x1234; h[AT]=0x83e0;                        // A1R5G5B5
    h=(u16*)data(2); for (u32 i=0;i<64;i++) h[i]=0x1234; h[AT]=0xf5a3;                        // A4R4G4B4
    _sys_memset(data(3),0x20,64); data(3)[AT]=0x99;                                           // B8
    t=(u32*)data(4); for (u32 i=0;i<64;i++) t[i]=0xff000000|i; t[morton(5,2)]=0xff336699;     // swizzled ARGB
    h=(u16*)data(5); for (u32 i=0;i<64;i++) h[i]=0; h[AT]=0x40c0;                             // G8B8
    t=(u32*)data(6); for (u32 i=0;i<64;i++) t[i]=0xff000000|i*0x040404; t[AT]=0xffc08040;     // linear ARGB
    { u8 *b=data(7); for (u32 k=0;k<4;k++) { static const u8 block[8]={0x1f,0xf8,0xe0,0x07,0x00,0x55,0xaa,0xff}; for (u32 i=0;i<8;i++) b[8*k+i]=block[i]; } }  // DXT1: rows of the four codes
    { u8 *b=data(8); static const u8 block[16]={0xff,0x00,0,0,0,0,0,0, 0x00,0xf8,0x1f,0x00,0,0x55,0,0}; for (u32 k=0;k<4;k++) for (u32 i=0;i<16;i++) b[16*k+i]=block[i]; }           // DXT5
    t=(u32*)data(9); { u32 *p=t; static const u32 c[4]={0xffff0000,0xff00ff00,0xff0000ff,0xffffffff}; for (u32 l=0,s=8;l<4;l++,s/=2) for (u32 y=0;y<s;y++,p+=8) for (u32 x=0;x<s;x++) p[x]=c[l]; } // a color per level
    t=(u32*)data(10); { static const u32 c[6]={0xffff0000,0xff800000,0xff00ff00,0xff008000,0xff0000ff,0xff000080}; for (u32 f=0;f<6;f++) for (u32 i=0;i<16;i++) t[f*32+i]=c[f]; }           // faces aligned to 128 bytes
    { float *f=(float*)data(11); for (u32 i=0;i<16;i++) { f[4*i]=1; f[4*i+1]=.25f; f[4*i+2]=.5f; f[4*i+3]=2; } }                                                                         // four floats, alpha first
    { h=(u16*)data(12); for (u32 i=0;i<16;i++) { h[4*i]=0x3c00; h[4*i+1]=0x3400; h[4*i+2]=0x3800; h[4*i+3]=0x3a00; } }                                                                    // four halves
    t=(u32*)data(13); for (u32 z=0;z<4;z++) for (u32 i=0;i<16;i++) t[16*z+i]=0xff000000|(z*0x40)<<16|0x55;                                                                                  // volume
    for (u32 frame=0;frame<120;frame++) {
        count=0; frame_begin(0xff102030); tiles_program(); fp_use(SHADERS,0x40); attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4);
        const float u=5.5f/8,v=2.5f/8; const u32 plain=0xaae4;
        #define LINEAR(slot,format,bytes) load(0,slot,0xa0|(format),2,0,1,8,8,0,8*(bytes),3,1,plain,0)
        LINEAR(0,4,2); check("R5G6B5",0xff00ff,u,v,0);
        LINEAR(1,2,2); check("A1R5G5B5",0x00ff00,u,v,0);
        LINEAR(2,3,2); check("A4R4G4B4",0x55aa33,u,v,0);
        LINEAR(3,1,1); check("B8",0x999999,u,v,0);
        load(0,4,0x85,2,0,1,8,8,0,0,3,1,plain,0); check("swizzled",0x336699,u,v,0);
        LINEAR(5,11,2); check("G8B8",0xc040c0,u,v,0);
        LINEAR(6,5,4); check("A8R8G8B8",0xc08040,u,v,0);
        load(0,6,0xe5,2,0,1,8,8,0,32,3,1,plain,0); check("texel coordinates",0xc08040,5.5f,2.5f,0);
        load(0,7,0x86,2,0,1,8,8,0,16,3,1,plain,0); check("DXT1 color 0",0xff00ff,.05f,.06f,0); check("DXT1 color 1",0x00ff00,.05f,.19f,0); check("DXT1 mix",0xaa55aa,.05f,.31f,0); check("DXT1 other mix",0x55aa55,.05f,.44f,0);
        load(0,8,0x88,2,0,1,8,8,0,32,3,1,plain,0); check("DXT5",0xff0000,.05f,.06f,0); check("DXT5 row 1",0x0000ff,.05f,.19f,0);
        load(0,6,0xa5,2,0,1,8,8,0,32,1,1,plain,0); check("repeat",0xc08040,u+3,v-2,0);
        load(0,6,0xa5,2,0,1,8,8,0,32,2,1,plain,0); check("mirror",0xc08040,2-u,v,0);
        load(0,6,0xa5,2,0,1,8,8,0,32,3,1,plain,0); check("clamp",0xfcfcfc,4,4,0);
        load(0,6,0xa5,2,0,1,8,8,0,32,4,1,plain,0); check("border",0x204060,4,4,0);
        load(0,6,0xa5,2,0,1,8,8,0,32,3,2,plain,0); check("bilinear",0x8c6c4c,6.f/8-.0001f,v,0);     // half (5,2) and half (6,2)
        load(0,6,0xa5,2,0,1,8,8,0,32,3,1,0xaa1b,0); check("remap",0x80c0ff,u,v,0);              // A R G B take B G R A
        load(0,9,0xa5,2,0,4,8,8,0,32,3,3,plain,256); check("level 1",0x00ff00,.3f,.3f,0);        // minimum level forces a smaller picture
        load(0,9,0xa5,2,0,4,8,8,0,32,3,3,plain,512); check("level 2",0x0000ff,.3f,.3f,0);
        load(0,9,0xa5,2,0,4,8,8,0,32,3,6,plain,384); check("between levels",0x008080,.3f,.3f,0);
        load(0,10,0x85,2,1,1,4,4,0,0,3,1,plain,0); check("cube +x",0xff0000,1,.1f,.2f); check("cube -y",0x008000,.1f,-1,.2f); check("cube +z",0x0000ff,.2f,.1f,1);
        load(0,11,0xbb,2,0,1,4,4,0,64,3,1,plain,0); check("4 floats",0xff8040,.4f,.4f,0);
        load(0,12,0xba,2,0,1,4,4,0,32,3,1,plain,0); check("4 halves",0xbf8040,.4f,.4f,0);
        load(0,13,0xa5,3,0,1,4,4,4,16,3,1,plain,0); check("volume",0x800055,.4f,.4f,.6f);
        int buffer=settled(); CHECK(buffer>=0);
        u32 seen=screen_at(buffer,4,4)==0xff102030; // the GPU may keep the picture to itself
        if (!frame && seen) checked=1;
        if (!frame && seen) for (u32 k=0;k<count;k++) { u32 c=screen_at(buffer,140+(k%8)*142,125+(k/8)*152); if (!close_to(c,expect[k].color,2)) { ++wrong; _sys_printf("%s: %06x, expected %06x\n",expect[k].name,c&0xffffff,expect[k].color); } }
    }
    CHECK(!wrong);
    if (!checked) { _sys_printf("TEXTURELAB %d tiles drawn, no access to the finished picture",(int)count); return 42; }
    _sys_printf("TEXTURELAB %d tiles with the right color",(int)count);
    return 42;
}
