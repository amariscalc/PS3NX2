// SPDX-License-Identifier: MIT
// Command buffer, display and microcode helpers for the graphics laboratories.
#pragma once
#include "guest.h"
typedef struct { u32 begin,end,current,callback; } Context;
typedef struct { u32 local,io,local_size,io_size,memory_clock,core_clock; } GcmConfig;
extern s32 _cellGcmInitBody(u32 *,u32,u32,void *),cellGcmGetConfiguration(GcmConfig *),cellGcmSetDisplayBuffer(u8,u32,u32,u32,u32),cellGcmSetFlipMode(u32);
extern s32 cellGcmSetFlip(Context *,u8),cellVideoOutConfigure(u32,void *,void *,u32),cellGcmSetWaitFlip(Context *);
typedef struct { u8 resolution,format,aspect,reserved[9]; u32 pitch; } VideoConfig;
enum { GW=1280, GH=720, GPITCH=GW*4, COLOR0=0, COLOR1=0x400000, DEPTHBUF=0x800000, SHADERS=0xc00000, ASSETS=0xd00000 };
static u8 io_area[0x100000] ALIGN(0x100000);
static u32 context_address; static GcmConfig config; static u32 back;
static Context *gcm(void) { return (Context*)(u64)context_address; }
static void __attribute__((noinline)) call_callback(Context *c,u32 words,const u32 *opd) { // 32 bit descriptor
    register u64 r3 __asm__("r3")=(u64)c; register u64 r4 __asm__("r4")=words; register u64 r5 __asm__("r5")=(u64)opd;
    __asm__ volatile("std 2,40(1)\n lwz 0,0(5)\n lwz 2,4(5)\n mtctr 0\n bctrl\n ld 2,40(1)":"+r"(r3),"+r"(r4),"+r"(r5)::"r0","r6","r7","r8","r9","r10","r11","r12","ctr","lr","cr0","cr1","cr5","cr6","cr7","memory");
}
static u32 *command(u32 words) { // room in the command buffer, wrapping through the firmware callback when full
    Context *c=gcm();
    if (c->current+4*words>c->end) call_callback(c,words,(const u32*)(u64)c->callback);
    u32 *p=(u32*)(u64)c->current; c->current+=4*words; return p;
}
static inline u32 bits(float f) { union { float f; u32 u; } v={f}; return v.u; }
static __attribute__((unused)) void put1(u32 m,u32 a) { u32 *p=command(2); p[0]=1u<<18|m; p[1]=a; }
static void putn(u32 m,const u32 *v,u32 n) { u32 *p=command(n+1); *p++=n<<18|m; while (n--) *p++=*v++; }
static void put4f(u32 m,float a,float b,float c,float d) { u32 v[4]={bits(a),bits(b),bits(c),bits(d)}; putn(m,v,4); }
static void constants(u32 index,const float *v,u32 count) { while (count--) { u32 *p=command(6); p[0]=5u<<18|0x1efc; p[1]=index++; for (u32 i=0;i<4;i++) p[2+i]=bits(*v++); } }
static u8 *local(u32 offset) { return (u8*)(u64)(config.local+offset); }
static int graphics_start(void) {
    VideoConfig v={2,0,0,{0},GPITCH};
    if (cellVideoOutConfigure(0,&v,0,0) || _cellGcmInitBody(&context_address,0x10000,sizeof io_area,io_area) || cellGcmGetConfiguration(&config)) return 0;
    if (cellGcmSetDisplayBuffer(0,COLOR0,GPITCH,GW,GH) || cellGcmSetDisplayBuffer(1,COLOR1,GPITCH,GW,GH) || cellGcmSetFlipMode(1)) return 0;
    back=0;
    return 1;
}
static void target(u32 offset,u32 w,u32 h,u32 pitch) {
    put1(0x208,8|2<<5|1<<8); put1(0x200,w<<16); put1(0x204,h<<16); put1(0x20c,pitch); put1(0x210,offset); put1(0x214,DEPTHBUF); put1(0x22c,GPITCH); put1(0x220,1);
    put1(0x194,0xfeed0000); put1(0x198,0xfeed0000); put1(0x8c0,w<<16); put1(0x8c4,h<<16);
    put4f(0xa20,w/2.f,h/2.f,.5f,0); put4f(0xa30,w/2.f,-(h/2.f),.5f,0);
}
static void clear(u32 argb) { put1(0x1d8c,0xffffff00); put1(0x1d90,argb); put1(0x1d94,0xf3); }
static void show(void) { cellGcmSetFlip(gcm(),(u8)back); cellGcmSetWaitFlip(gcm()); back^=1; }
static void frame_begin(u32 argb) { target(back?COLOR1:COLOR0,GW,GH,GPITCH); clear(argb); }
// Vertex programs: vector operations with up to three sources.
enum { VMOV=1,VMUL,VADD,VMAD,VDP3,VDPH,VDP4 };
enum { XYZW=0x1b, XXXX=0, YYYY=0x55, ZZZZ=0xaa, WWWW=0xff };
#define VT(r) (XYZW<<8|(r)<<2|1)
#define VI 0x1b02u
#define VC 0x1b03u
static u32 vp_slot;
static void vp_begin(void) { vp_slot=0; put1(0x1e9c,0); }
static void vp(u32 op,u32 temp,u32 output,u32 mask,u32 input,u32 constant,u32 a,u32 b,u32 c,int last) { // mask: x=8 y=4 z=2 w=1. temp 63 and output 31 mean none
    u32 *p=command(5);
    p[0]=4u<<18|(0xb80); p[1]=0x00001c6cu|temp<<15|(output!=31?1u<<30:0); p[2]=op<<22|constant<<12|input<<8|a>>9; p[3]=(a&511)<<23|b<<6|c>>11; p[4]=(c&2047)<<21|mask<<13|63u<<7|output<<2|(u32)last; vp_slot++;
}
static void vp_end(u32 inputs,u32 outputs) { put1(0x1ea0,0); put1(0x1ff0,inputs); put1(0x1ff4,outputs); }
// Fragment programs. Sources: FT(r) temporary, FH(h) half, FI input, FC constant.
#define FT(r) (0xe4u<<9|(r)<<2)
#define FH(r) (0xe4u<<9|(r)<<2|1u<<8)
#define FI (0xe4u<<9|1)
#define FC (0xe4u<<9|2)
#define SW(s,v) (((s)&~(0xffu<<9))|(u32)(v)<<9)
#define NEG(s) ((s)|1u<<17)
enum { FMOV=1,FMUL,FADD,FMAD,FDP3,FDP4,FMAX=9,FMIN=8,FSLT=0xa,FFRC=0x10,FTEX=0x17,FRCP=0x1a,FRSQ,FEX2,FLG2,FLRP=0x1f,FCOS=0x22,FSIN,FPOW=0x26,FKIL=0x12,FDP2=0x38,FNRM };
static u32 fp_words,fp_at;
static u32 swap(u32 v) { return v<<16|v>>16; }
static void fp_begin(u32 offset) { fp_at=offset; fp_words=0; }
static void fp_word(u32 v) { ((u32*)local(fp_at))[fp_words++]=swap(v); }
static void fp(u32 op,u32 dst,u32 mask,u32 input,u32 unit,u32 flags,u32 a,u32 b,u32 c) { // mask x=1..w=8, flags: 1u<<31 saturate, 1 end, 1<<8 set condition
    fp_word(op<<24|mask<<9|dst<<1|input<<13|unit<<17|flags); fp_word(a|((flags>>1&7)<<18)|0xe4u<<21|(flags&14?0:7u<<18)); fp_word(b); fp_word(c);
}
static __attribute__((unused)) void fp_cond(u32 op,u32 dst,u32 mask,u32 input,u32 test,u32 swizzle,u32 a,u32 b,u32 c) { fp_word(op<<24|mask<<9|dst<<1|input<<13); fp_word(a|test<<18|swizzle<<21); fp_word(b); fp_word(c); }
static void fp_const(float x,float y,float z,float w) { fp_word(bits(x)); fp_word(bits(y)); fp_word(bits(z)); fp_word(bits(w)); }
static void fp_use(u32 offset,u32 control) { put1(0x8e4,offset|1); put1(0x1d60,control); }
static void attribute(u32 index,u32 offset,u32 stride,u32 size) { put1(0x1740+4*index,size?stride<<8|size<<4|2:2); put1(0x1680+4*index,offset); }
static void draw(u32 primitive,u32 first,u32 count) { put1(0x1808,primitive); while (count) { u32 n=count>256?256:count; put1(0x1814,(n-1)<<24|first); first+=n; count-=n; } put1(0x1808,0); }
static __attribute__((unused)) void texture(u32 unit,u32 offset,u32 format,u32 w,u32 h,u32 pitch,u32 wrap,u32 filter) {
    u32 at=0x1a00+32*unit; u32 v[8]={offset,1|1<<3|2<<4|format<<8|1<<16,wrap|wrap<<8|3<<16,1u<<31,0xaae4,filter<<16|filter<<24,w<<16|h,0};
    putn(at,v,8); put1(0x1840+4*unit,pitch);
}
// Small math without a library
static inline float fsqrt(float x) { float r; __asm__("fsqrts %0,%1":"=f"(r):"f"(x)); return r; }
static __attribute__((unused)) float sine(float x) { // enough for animation
    x*=.15915494f; x-=(float)(s32)x; if (x<0) x+=1; if (x>.5f) return -sine((x-.5f)*6.2831853f);
    float t=x*2; float p=4*t*(1-t); return .225f*(p*p-p)+p;
}
static __attribute__((unused)) float cosine(float x) { return sine(x+1.5707963f); }
static __attribute__((unused)) void identity(float *m) { for (u32 i=0;i<16;i++) m[i]=i%5?0:1; }
static __attribute__((unused)) void multiply(float *o,const float *a,const float *b) { // rows
    float r[16]; for (u32 i=0;i<4;i++) for (u32 j=0;j<4;j++) { float s=0; for (u32 k=0;k<4;k++) s+=a[4*i+k]*b[4*k+j]; r[4*i+j]=s; } for (u32 i=0;i<16;i++) o[i]=r[i];
}
static __attribute__((unused)) void perspective(float *m,float f,float aspect,float n,float z) { for (u32 i=0;i<16;i++) m[i]=0; m[0]=f/aspect; m[5]=f; m[10]=(z+n)/(n-z); m[11]=2*z*n/(n-z); m[14]=-1; }
// Pad
typedef struct { s32 length; u16 half[64]; } PadData;
extern s32 cellPadInit(u32),cellPadGetData(u32,PadData *);
