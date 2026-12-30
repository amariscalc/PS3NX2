// SPDX-License-Identifier: MIT
// Same RSX state on the reference rasterizer and on the GPU backend: pixels are
// compared. Random microcode covers the SPIR-V generator, directed draws the
// fixed functions, and each argument is a guest title rendered on both.
#include "gpu.h"
#include "guest.h"
#include "rsx.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
GpuDevice *gpu_vulkan_create(void);
enum { W=64,H=48,PITCH=W*4,VRAM=1<<20,FP=0x40000,VTX=0x50000,TEX=0x60000,DEPTH=0x20000 };
static uint32_t seed=1;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; return seed; }
static void be(uint8_t *p,uint32_t v) { p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }
static void bef(uint8_t *p,float f) { uint32_t v; memcpy(&v,&f,4); be(p,v); }
static uint32_t fb(float f) { uint32_t v; memcpy(&v,&f,4); return v; }
typedef struct { Rsx *x; uint8_t *ram; } Side;
static Side side(int gpu,unsigned scale) {
    Side s={rsx_create(),calloc(1,VRAM)};
    s.x->vram=s.ram; s.x->vram_size=VRAM;
    if (gpu) { GpuDevice *d=gpu_vulkan_create(); if (!d) { puts("SKIP: no Vulkan device"); exit(77); } assert(rsx_gpu_attach(s.x,d,scale)); }
    return s;
}
static void drop(Side *s) { rsx_destroy(s->x); free(s->ram); }
static void both(Side s[2],uint32_t m,uint32_t v) { RsxStatus a=rsx_method(s[0].x,m,v),b=rsx_method(s[1].x,m,v); if (a!=b || a) { printf("method %x=%x: %d %d %s / %s\n",m,v,a,b,s[0].x->error,s[1].x->error); assert(0); } }
#define M(m,v) both(s,(m),(v))
static void memory(Side s[2],uint32_t at,const uint8_t *p,size_t n) { for (int i=0;i<2;i++) { memcpy(s[i].ram+at,p,n); rsx_stored(s[i].x,RSX_LOCAL,at,n); } }
static void frame(Side s[2]) { // target, depth, viewport
    M(0x208,8|2<<5|1<<8); M(0x200,W<<16); M(0x204,H<<16); M(0x20c,PITCH); M(0x210,0); M(0x214,DEPTH); M(0x22c,PITCH); M(0x220,1); M(0x194,0xfeed0000); M(0x198,0xfeed0000);
    M(0x8c0,W<<16); M(0x8c4,H<<16);
    M(0xa20,fb(W/2.f)); M(0xa24,fb(H/2.f)); M(0xa28,fb(.5f)); M(0xa2c,0); M(0xa30,fb(W/2.f)); M(0xa34,fb(-H/2.f)); M(0xa38,fb(.5f)); M(0xa3c,0);
    M(0x1d8c,0xffffff00); M(0x1d90,0xff203040); M(0x1d94,0xf3);
}
// Program with attributes 0..n-1 copied to HPOS, COL0, TEX0...
static const uint8_t outputs[]={0,1,7,8,2,9,10,5};
static void vertex_program(Side s[2],unsigned n) {
    M(0x1e9c,0);
    for (unsigned i=0;i<n;i++) {
        uint32_t src=0x1b<<8|2;
        M(0xb80,0x401f9c6c); M(0xb84,1u<<22|i<<8|src>>9); M(0xb88,(src&511)<<23|0x0106c083); M(0xb8c,0x6041ff80|(uint32_t)outputs[i]<<2|(i+1==n));
    }
    M(0x1ea0,0);
}
static unsigned vertex_layout(Side s[2],unsigned n) { for (unsigned i=0;i<16;i++) { M(0x1740+4*i,i<n?(n*16)<<8|4<<4|2:2); M(0x1680+4*i,i<n?VTX+16*i:0); } return n*16; }
static uint32_t half(uint32_t v) { return v<<16|v>>16; }
static void fragment(Side s[2],const uint32_t *w,unsigned n,unsigned control) {
    uint8_t b[RSX_FP_MAX*16];
    for (unsigned i=0;i<n;i++) be(b+4*i,half(w[i]));
    memory(s,FP,b,4*n);
    M(0x8e4,FP|1); M(0x1d60,control);
}
typedef struct { unsigned worst,over; double mean; } Difference;
static Difference compare(Side s[2],unsigned limit) {
    if (s[1].x->backend->sync) s[1].x->backend->sync(s[1].x);
    Difference d={0};
    for (unsigned i=0;i<W*H*4;i++) { unsigned a=s[0].ram[i],b=s[1].ram[i],e=a>b?a-b:b-a; if (e>d.worst) d.worst=e; d.over+=e>limit; d.mean+=e; }
    d.mean/=W*H*4;
    return d;
}
static void dump(Side s[2],const char *name) {
    char p[96]; snprintf(p,sizeof p,"/tmp/%s.ppm",name); FILE *f=fopen(p,"wb"); if (!f) return;
    fprintf(f,"P6 %d %d 255\n",W*2,H);
    for (int y=0;y<H;y++) for (int k=0;k<2;k++) for (int x=0;x<W;x++) fwrite(s[k].ram+y*PITCH+4*x+1,1,3,f);
    fclose(f);
}
static int nudge; // the second side gets inputs that differ in the last bits
static void quad(Side s[2],unsigned attributes,float z) { // clip space rectangle with varied interpolants and w
    uint8_t b[4*8*16];
    static const float at[4][2]={{-1,-1},{1,-1},{1,1},{-1,1}};
    for (unsigned v=0;v<4;v++) for (unsigned a=0;a<attributes;a++) for (unsigned i=0;i<4;i++) {
        float w=v&1?1.5f:1,f=!a?(i<2?at[v][i]*w:i==2?z*w:w):i==3?1:(float)((v*5+a*3+i*7)%11)/5-.9f;
        if (a==1) f=(float)((v*3+i*5)%7)/6;
        bef(b+(v*attributes+a)*16+4*i,f);
    }
    memory(s,VTX,b,attributes*64);
    if (nudge) for (unsigned i=64;i<attributes*64;i+=4) { uint8_t *q=s[1].ram+VTX+i; uint32_t v=(uint32_t)q[0]<<24|(uint32_t)q[1]<<16|(uint32_t)q[2]<<8|q[3]; float f; memcpy(&f,&v,4); bef(q,f*(1+0x1p-22f)); }
    M(0x1808,8); M(0x1814,3u<<24); M(0x1808,0);
}
static void list(const RsxProgram *q0) {
    const RsxProgram p=*q0;
    for (unsigned i=0;i<p.count;i++) {
        const RsxInst *q=p.inst+i;
        printf("%2u %-5s %c%d.%x%s prec%u scale%u cc%u test%u:%u sw%u%u%u%u",i,rsx_op_name(q->op),q->half?'H':'R',q->temp,q->mask,q->saturate?"_sat":"",q->precision,q->scale,q->set_cc,q->test,q->test_reg,q->test_swizzle[0],q->test_swizzle[1],q->test_swizzle[2],q->test_swizzle[3]);
        for (unsigned k=0;k<3;k++) if (q->src[k].kind) { const RsxSrc *r=q->src+k; printf("  %s%s%u.%u%u%u%u%s p%u",r->negate?"-":"",r->kind==1?r->half?"H":"R":r->kind==2?"in":"c",r->index,r->swizzle[0],r->swizzle[1],r->swizzle[2],r->swizzle[3],r->absolute?"|abs|":"",r->precision); if (r->kind==3 && p.fragment) printf(" {%g %g %g %g}",p.literal[r->index][0],p.literal[r->index][1],p.literal[r->index][2],p.literal[r->index][3]); }
        printf("  ->%u,%u n%u o%u%s\n",q->target,q->done,q->count,q->output,q->paired?" +":"");
    }
}
// ---- Random fragment programs
static uint32_t source(unsigned regs,int *constant) {
    unsigned kind=rnd()%8;
    uint32_t v=(rnd()&255)<<9|(rnd()&1)<<17;
    if (kind<5) { unsigned h=rnd()&1; return v|(uint32_t)h<<8|(rnd()%(h?2*regs:regs))<<2; }
    if (kind<7) return v|1;
    *constant=1;
    return v|2;
}
static int random_fragment(Side s[2],unsigned round) {
    static const uint8_t ops[]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,0x22,0x23,0x38,0x39,0x3a,0x36,0x2e,0x26,0x13,0x14,0x27,0x28};
    uint32_t w[RSX_FP_MAX*8]; unsigned n=0,count=4+rnd()%16,depth=0,open_at=0,close=0;
    int smooth=1;
    for (unsigned i=0;i<4;i++) { // seed registers from the interpolants
        uint32_t src=0xe4<<9|1;
        w[n++]=1u<<24|15u<<9|(uint32_t)i<<1|(1+i)<<13; w[n++]=src|7u<<18|0xe4u<<21; w[n++]=0; w[n++]=0;
    }
    for (unsigned k=0;k<count;k++) {
        if (!depth && rnd()%6==0 && k+3<count) { // IF or a counted loop around the next instructions
            int loop=rnd()&1;
            open_at=n; w[n++]=(uint32_t)(loop?3:2)<<24|15u<<9; w[n++]=(loop?7u:1+rnd()%6)<<18|(rnd()&255)<<21; w[n++]=1u<<31|(loop?(1+rnd()%4)<<2|1u<<19:0); w[n++]=0;
            depth=1; close=k+2+rnd()%2;
            continue;
        }
        unsigned op=ops[rnd()%sizeof ops],h=rnd()&1,dst=rnd()%(h?8:4),in=1+rnd()%4;
        int c[3]={0};
        uint32_t a=source(4,c),b=source(4,c+1),d=source(4,c+2),cond=rnd()%4?7:rnd()%7+1;
        if (op==14 || op==15 || op==0x36) smooth=1;
        w[n++]=op<<24|(1+rnd()%15)<<9|h<<7|dst<<1|in<<13|(rnd()%5==0)<<31|(rnd()%6==0)<<8|(rnd()%8?0:rnd()&3)<<22;
        w[n++]=(a&~(op==0x26||op==0x1d?1u<<17:0))|cond<<18|(cond==7?0xe4u:rnd()&255)<<21|(rnd()%6==0||op==0x26||op==0x1d)<<29; // logarithms of negative numbers are undefined
        w[n++]=b|(rnd()%6==0)<<18|(rnd()%6?0:(uint32_t[]){1,2,3,5,6,7}[rnd()%6])<<28;
        w[n++]=d|(rnd()%6==0)<<18;
        static const uint8_t used[64]={[1]=1,2,2,3,2,2,2,2,2,2,2,2,2,2,2,1,1,[0x13]=1,1,[0x1a]=1,1,1,1,1,3,[0x22]=1,1,1,1,2,1,1,[0x2e]=3,[0x36]=2,[0x38]=2,1,2};
        if ((used[op]>0 && c[0]) || (used[op]>1 && c[1]) || (used[op]>2 && c[2])) for (unsigned i=0;i<4;i++) { float f=(float)(int)(rnd()%17)/4-2; w[n++]=fb(f); }
        if (depth && k>=close) { // targets are word offsets
            if (w[open_at]>>24==3) w[open_at+3]=n; else { w[open_at+2]|=n; w[open_at+3]=n; }
            depth=0;
        }
    }
    if (depth) { if (w[open_at]>>24==3) w[open_at+3]=n; else { w[open_at+2]|=n; w[open_at+3]=n; } }
    // Saturate the result so that formats cannot hide differences, and end.
    w[n++]=1u<<24|15u<<9|1u<<31|1; w[n++]=0xe4<<9|7u<<18|0xe4u<<21; w[n++]=0; w[n++]=0;
    static RsxProgram p;
    static uint32_t swapped[RSX_FP_MAX*8];
    for (unsigned i=0;i<n;i++) swapped[i]=half(w[i]);
    if (!rsx_decode_fragment(&p,swapped,n)) { printf("round %u: %s\n",round,p.error); return -1; }
    if (getenv("DUMP") && atoi(getenv("DUMP"))==(int)round) list(&p);
    fragment(s,w,n,0x40);
    M(0x1d94,0xf3);
    quad(s,8,.3f);
    (void)smooth;
    return 1;
}
// ---- Random vertex programs: results travel through colors and coordinates
static void random_vertex(Side s[2]) {
    unsigned n=0,count=3+rnd()%10;
    uint32_t w[64][4];
    memset(w,0,sizeof w);
    int branches=rnd()&1;
    #define SRC(kind,idx) ((rnd()&255)<<8|(rnd()&1)<<16|(idx)<<2|(kind))
    for (unsigned k=0;k<count;k++,n++) {
        static const uint8_t vec[]={1,2,3,4,5,6,7,8,9,10,11,12,14,15,16,17,18,19,20,21,22};
        static const uint8_t sca[]={0,0,1,2,3,4,5,6,7,13,14,15,16};
        unsigned v=vec[rnd()%sizeof vec],sc=sca[rnd()%sizeof sca],in=rnd()%4+1,cst=rnd()%8;
        uint32_t a[3];
        for (unsigned i=0;i<3;i++) { unsigned t=rnd()%3; a[i]=t==0 && k?SRC(1,rnd()%4):t==1?SRC(2,0):SRC(3,0); }
        w[n][0]=63u<<15|(rnd()%4?7u:rnd()&7)<<10|1u<<13|0x6c<<0|(rnd()&7)<<21|(rnd()%5==0)<<26;
        w[n][0]=(w[n][0]&~(63u<<15))|(rnd()%4)<<15;
        if (rnd()%5==0) w[n][0]=(w[n][0]&~(63u<<15))|63u<<15|1u<<14;       // vector result to the condition register
        w[n][1]=sc<<27|v<<22|cst<<12|in<<8|a[0]>>9;
        w[n][2]=(a[0]&511)<<23|a[1]<<6|a[2]>>11;
        w[n][3]=(a[2]&2047)<<21|(1+rnd()%15)<<13|(sc?1+rnd()%15:0)<<17|(sc?rnd()%4:63u)<<7|31u<<2;
        if (branches && k && rnd()%4==0) { // skip ahead on a condition
            ++n;
            unsigned to=n+2;
            w[n][0]=63u<<15|1u<<13|(1+rnd()%6)<<10|(rnd()&255)<<2; w[n][1]=9u<<27; w[n][2]=0; w[n][3]=to<<29|63u<<7|31u<<2;
            w[n][2]=to>>3; ++n;
            memcpy(w[n],w[n-2],16);
        }
    }
    for (unsigned i=0;i<4;i++,n++) { // R0..R3 and position
        uint32_t src=0x1b<<8|i<<2|1;
        w[n][0]=0x401f9c6c|1u<<26; // saturated: interpolating infinities is undefined
        w[n][1]=1u<<22|src>>9; w[n][2]=(src&511)<<23; w[n][3]=15u<<13|63u<<7|(uint32_t)(i?6+i:1)<<2;
    }
    uint32_t src=0x1b<<8|2;
    w[n][0]=0x401f9c6c; w[n][1]=1u<<22|src>>9; w[n][2]=(src&511)<<23; w[n][3]=15u<<13|63u<<7|1; ++n;
    M(0x1e9c,0);
    for (unsigned i=0;i<n;i++) for (unsigned j=0;j<4;j++) M(0xb80+4*j,w[i][j]);
    M(0x1ea0,0);
    for (unsigned i=0;i<8;i++) { M(0x1efc,i); for (unsigned j=0;j<4;j++) M(0x1f00+4*j,fb((float)(int)(rnd()%17)/4-2)); }
}
static void combine(Side s[2]) { // shows differences in any component
    uint32_t e=fb(.125f),h=fb(.5f),w[]={ // R0 = TEX0/8+.5, R0 += TEX1/8, R0 = R0*.75 + COL0*.25
        0x04u<<24|15u<<9|0u<<1|4u<<13,0xe4<<9|1|7u<<18|0xe4u<<21,0x00<<9|2,0x55<<9|2,e,h,0,0,
        0x04u<<24|15u<<9|0u<<1|5u<<13,0xe4<<9|1|7u<<18|0xe4u<<21,0x00<<9|2,0xe4<<9|0,e,0,0,0,
        0x1fu<<24|15u<<9|0u<<1|1u<<13|1,0x00<<9|2|7u<<18|0xe4u<<21,0xe4<<9|1,0xe4<<9|0,fb(.25f),0,0,0};
    fragment(s,w,24,0x40);
}
static unsigned worst_over;
static void check(Side s[2],const char *name,unsigned limit,unsigned allowed) {
    Difference d=compare(s,limit);
    if (d.over>worst_over) worst_over=d.over;
    if (d.over>allowed) { printf("%s: %u bytes over %u, worst %u, mean %.3f\n",name,d.over,limit,d.worst,d.mean); dump(s,"rsx_diff"); assert(0); }
}
static void mov_color(Side s[2],unsigned control) { uint32_t w[]={0x01u<<24|15u<<9|1u<<13|1,0xe4<<9|1|7u<<18|0xe4u<<21,0,0}; fragment(s,w,4,control); }
static void triangle(Side s[2],const float p[3][3],uint32_t color) {
    uint8_t b[3*32];
    for (unsigned v=0;v<3;v++) for (unsigned i=0;i<4;i++) { bef(b+32*v+4*i,i<3?p[v][i]:1); bef(b+32*v+16+4*i,(float)(color>>(i==3?24:16-8*i)&255)/255); }
    memory(s,VTX,b,sizeof b);
    M(0x1808,5); M(0x1814,2u<<24); M(0x1808,0);
}
static void fixed_function(Side s[2]) {
    static const float a[3][3]={{-.9f,-.9f,-.5f},{.8f,-.7f,.2f},{-.2f,.9f,.6f}},b[3][3]={{.9f,-.8f,.1f},{-.8f,.1f,.1f},{.7f,.9f,.1f}};
    frame(s); vertex_program(s,2); vertex_layout(s,2); mov_color(s,0x40);
    unsigned cases=0;
    for (unsigned fn=0;fn<8;fn++) for (unsigned write=0;write<2;write++) { // depth functions
        M(0x1d94,0xf3); M(0xa74,1); M(0xa70,write); M(0xa6c,0x200+fn);
        M(0xa6c,0x207); triangle(s,a,0xffc08040); M(0xa6c,0x200+fn); triangle(s,b,0xff10e0f0); triangle(s,a,0x804080ff);
        check(s,"depth",2,120); ++cases;
    }
    M(0xa70,1); M(0xa6c,0x203);
    static const uint16_t ops[]={0x1e00,0,0x1e01,0x1e02,0x1e03,0x150a,0x8507,0x8508};
    M(0x328,1);
    for (unsigned k=0;k<32;k++) { // stencil, with separate back faces every other time
        M(0x1d8c,0xffffff00|(k*37&255)); M(0x1d94,0xf3);
        for (unsigned f=0;f<2;f++) { unsigned r=0x32c+0x20*f; M(r,k&3?255:0x3c); M(r+4,0x207); M(r+8,k*5+f); M(r+12,255); M(r+16,ops[k%8]); M(r+20,ops[(k/2+f)%8]); M(r+24,ops[(k/4+3)%8]); }
        M(0x348,k&1);
        triangle(s,a,0xff00ff00); triangle(s,b,0xffff0000);
        M(0x330,0x200+k%8); M(0x350,0x200+k%8); M(0x334,k*7); M(0x354,k*3);
        triangle(s,a,0xff2030f0); triangle(s,b,0xffffff20);
        check(s,"stencil",2,160); ++cases;
    }
    M(0x328,0); M(0xa74,0); M(0x1d8c,0xffffff00);
    static const uint16_t factors[]={0,1,0x300,0x301,0x302,0x303,0x304,0x305,0x306,0x307,0x308,0x8001,0x8002,0x8003,0x8004},equations[]={0x8006,0x800a,0x800b,0x8007,0x8008};
    M(0x310,1); M(0x31c,0x60a030f0); M(0x1d90,0x9050c070);
    for (unsigned k=0;k<75;k++) {
        M(0x1d94,0xf0);
        M(0x314,factors[k%15]|(uint32_t)factors[(k*7+3)%15]<<16); M(0x318,factors[(k*4+1)%15]|(uint32_t)factors[(k*11+5)%15]<<16); M(0x320,equations[k%5]|(uint32_t)equations[k/5%5]<<16);
        M(0x324,k%6?0x01010101:0x01000100);
        triangle(s,a,0xa0c08040); triangle(s,b,0x6010e0f0);
        check(s,"blend",3,160); ++cases;
    }
    M(0x310,0); M(0x324,0x01010101); M(0x1d90,0xff203040);
    for (unsigned k=0;k<32;k++) { // logic operations, which win over blending
        M(0x1d94,0xf0); M(0x374,1); M(0x378,0x1500+k%16); M(0x310,k>>4); M(0x324,k%5?0x01010101:0x01000100);
        triangle(s,a,0xffc05a81); triangle(s,b,0xff10e0f0);
        check(s,"logic operation",1,0); ++cases;
    }
    M(0x374,0); M(0x310,0); M(0x324,0x01010101);
    for (unsigned k=0;k<12;k++) { // culling
        M(0x1d94,0xf0); M(0x183c,1); M(0x1830,k%3==0?0x404:k%3==1?0x405:0x408); M(0x1834,0x900+(k/3&1));
        triangle(s,a,0xff80ff00); triangle(s,((const float[3][3]){{.9f,-.8f,0},{.7f,.9f,0},{-.8f,.1f,0}}),0xff0080ff);
        check(s,"culling",2,100); ++cases;
    }
    M(0x183c,0);
    for (unsigned fn=0;fn<8;fn++) { // alpha test over a gradient
        M(0x1d94,0xf0); M(0x304,1); M(0x308,0x200+fn); M(0x30c,128); quad(s,2,0); check(s,"alpha test",2,400); ++cases;
    }
    M(0x304,0);
    M(0x368,0x1d00); M(0x1d94,0xf0); quad(s,2,0); check(s,"flat shading",2,0); M(0x368,0x1d01); ++cases;
    M(0x1d94,0xf0); M(0x8c0,20u<<16|9); M(0x8c4,30u<<16|7); quad(s,2,0); M(0x1d90,0x40ff00ff); M(0x8c0,10u<<16|30); M(0x1d94,0xf0); M(0x1d94,0x50); check(s,"scissor",2,30); M(0x8c0,W<<16); M(0x8c4,H<<16); ++cases;
    // Near and far clipping, then depth clamp
    M(0x1d90,0xff203040);
    for (unsigned k=0;k<2;k++) { M(0x1d94,0xf3); M(0x1d78,k^1); triangle(s,(const float[3][3]){{-.9f,-.9f,-2},{.8f,-.7f,.2f},{-.2f,.9f,2.6f}},0xffc08040); check(s,"clipping",2,120); ++cases; }
    M(0x1d78,1);
    // Polygon offset pulls the second triangle in front
    M(0xa74,1); M(0xa6c,0x201); M(0x1d94,0xf3); triangle(s,a,0xffc08040); M(0xa68,1); M(0xa78,fb(-1)); M(0xa7c,fb(-16)); triangle(s,a,0xff10e0f0); check(s,"polygon offset",2,60); M(0xa68,0); M(0xa74,0); ++cases;
    // Occlusion count
    M(0x17cc,1); uint32_t z0=s[0].x->counters.zpass; triangle(s,a,0xffffffff); s[1].x->backend->sync(s[1].x); M(0x17cc,0);
    unsigned n0=s[0].x->counters.zpass-z0,n1=s[1].x->counters.zpass; assert(n0 && n1 && abs((int)n0-(int)n1)<30); ++cases;
    // Every surface format
    static const uint8_t formats[]={3,5,8,9,10,11,12,13,15,16};
    for (unsigned k=0;k<sizeof formats;k++) {
        unsigned f=formats[k];
        M(0x208,f|2<<5|1<<8); M(0x20c,W*16); M(0x1d94,0xf0); quad(s,2,0); M(0x310,1); M(0x314,0x03020302); M(0x318,0x03030303); triangle(s,a,0x80ff8040); M(0x310,0);
        s[1].x->backend->sync(s[1].x);
        unsigned bad=0;
        static const uint8_t bytes[]={[3]=2,[5]=4,[8]=4,[9]=1,[10]=2,[11]=8,[12]=16,[13]=4,[15]=4,[16]=4};
        for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x++) {
            float p[4],q[4]; rsx_unpack_color(f,s[0].ram+y*W*16+x*bytes[f],p); rsx_unpack_color(f,s[1].ram+y*W*16+x*bytes[f],q);
            for (unsigned i=0;i<4;i++) bad+=!(fabsf(p[i]-q[i])<(f==3?.07f:.02f));
        }
        if (bad>200) { printf("format %u: %u\n",f,bad); assert(0); }
        ++cases;
    }
    M(0x20c,PITCH); M(0x208,8|2<<5|1<<8);
    printf("  fixed function: %u cases\n",cases);
}
static void textures(Side s[2]) {
    // R0 = TEX0 sample, unit 0
    uint32_t w[]={0x17u<<24|15u<<9|4u<<13|1,0xe4<<9|1|7u<<18|0xe4u<<21,0,0};
    static uint8_t data[65536];
    for (unsigned i=0;i<sizeof data;i++) data[i]=(uint8_t)(rnd()>>9);
    // keep half and single floats finite
    memory(s,TEX,data,sizeof data);
    frame(s); vertex_program(s,3); vertex_layout(s,3);
    fragment(s,w,4,0x40);
    static const uint8_t formats[]={1,2,3,4,5,6,7,8,11,15,18,20,21,23,29,30};
    unsigned cases=0;
    for (unsigned k=0;k<sizeof formats*6;k++) {
        unsigned f=formats[k%sizeof formats],linear=k/sizeof formats&1,block=f>=6 && f<=8,wrap=(unsigned[]){1,2,3,4,1,3}[k/sizeof formats],levels=k/sizeof formats>=4?4:1,filter=k/sizeof formats%3==2?1:2;
        static const uint8_t bytes[]={0,1,2,2,2,4,8,16,16,0,0,2,0,0,0,2,4,4,2,2,2,4,0,2,0,0,8,16,4,2,4,4};
        M(0x1a00,TEX); M(0x1a04,1|1<<3|2<<4|(uint32_t)((linear?0x20:0)|f)<<8|levels<<16); M(0x1a08,wrap|wrap<<8|3<<16); M(0x1a0c,1u<<31|(uint32_t)(levels>1?0xfff:0)<<7); M(0x1a10,k%5==4?0xaa1b:0xaae4);
        M(0x1a14,(uint32_t)(levels>1?6:filter)<<16|filter<<24); M(0x1a18,32u<<16|16); M(0x1a1c,0x80ff4020); M(0x1840,block?8*bytes[f]:32*bytes[f]);
        M(0x1d94,0xf0); quad(s,3,0);
        if (f==20 || f==21) check(s,"depth texture",8,2000); else check(s,"texture",levels>1?24:9,levels>1?900:500);
        ++cases;
    }
    // Rendering to a texture and sampling it back
    M(0x1a04,1|1<<3|2<<4|0xa5u<<8|1<<16); M(0x1a08,0x30303); M(0x1a10,0xaae4); M(0x1a14,2<<16|2<<24);
    M(0x210,0x70000); mov_color(s,0x40); M(0x1d94,0xf0); quad(s,3,0);
    M(0x210,0); M(0x1a00,0x70000); M(0x1a18,W<<16|H); M(0x1840,PITCH); fragment(s,w,4,0x40); M(0x1d94,0xf0); quad(s,3,0);
    check(s,"render to texture",9,500); ++cases;
    printf("  textures: %u cases\n",cases);
}
static uint64_t digest[2][8]; static unsigned shown[2]; static int which; static uint8_t *kept[2][8]; static unsigned kept_w,kept_h;
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)u;
    unsigned n=shown[which]++;
    if (n%30==5 && n/30<8) { uint8_t *c=malloc((size_t)w*h*4); for (unsigned y=0;y<h;y++) memcpy(c+(size_t)y*w*4,p+(size_t)y*pitch,(size_t)w*4); kept[which][n/30]=c; kept_w=w; kept_h=h; }
    return n<110;
}
static GpuDevice *vulkan(void) { return gpu_vulkan_create(); }
// The same frames shown straight from the render targets, scaled one to one with a border.
extern void (*gpu_vulkan_screen)(const uint8_t *,unsigned,unsigned);
static uint8_t *direct[8]; static unsigned direct_frames,screen_w,screen_h;
static void on_screen(const uint8_t *p,unsigned w,unsigned h) {
    unsigned n=direct_frames++;
    if (n%30==5 && n/30<8) { direct[n/30]=malloc((size_t)w*h*4); memcpy(direct[n/30],p,(size_t)w*h*4); }
    screen_w=w; screen_h=h;
}
static GpuDevice *vulkan_screen(void) { GpuDevice *d=gpu_vulkan_create(); assert(d && d->open(d,NULL,kept_w+16,kept_h+8,3)); gpu_vulkan_screen=on_screen; return d; }
static const GpuPresent *options(void *u,unsigned w,unsigned h) { (void)u; static GpuPresent p; p=(GpuPresent){.left=8,.top=4,.right=8+w,.bottom=4+h}; return &p; }
static int more(void *u) { (void)u; return direct_frames<110; }
static void title(const char *path) {
    static GuestReport r[2];
    for (which=0;which<2;which++) {
        GuestIO io={.storage="/tmp/ps3nx2-labs",.present=present,.unbounded=1,.budget=2000000000,.gpu=which?vulkan:NULL};
        shown[which]=0;
        guest_run_io(path,NULL,r+which,&io);
        if (r[which].rsx_error[0]) printf("  %s: %s\n",path,r[which].rsx_error);
        assert(shown[which]>100);
    }
    static GuestReport straight;
    for (int threads=0;threads<2;threads++) {
        GuestIO io={.storage="/tmp/ps3nx2-labs",.present=present,.frame=options,.poll=more,.unbounded=1,.budget=2000000000,.gpu=vulkan_screen,.rsx_thread=threads};
        direct_frames=0; which=1; unsigned copies=shown[1];
        guest_run_io(path,NULL,&straight,&io);
        gpu_vulkan_screen=NULL;
        if (direct_frames<=100 || shown[1]!=copies || straight.rsx_error[0]) printf("  %s (threads %d): %u direct, %u copied, %s %s\n",path,threads,direct_frames,shown[1]-copies,straight.rsx_error,straight.tty);
        assert(!straight.rsx_error[0] && direct_frames>100 && shown[1]==copies && screen_w==kept_w+16);
        for (unsigned i=0;i<8;i++) if (direct[i] && kept[1][i]) {
            unsigned over=0;
            for (unsigned y=0;y<kept_h;y++) for (unsigned x=0;x<kept_w;x++) for (unsigned k=0;k<3;k++) over+=direct[i][4*((size_t)(y+4)*screen_w+x+8)+k]!=kept[1][i][4*((size_t)y*kept_w+x)+k+1];
            if (over) printf("  %s direct frame %u: %u bytes differ from the copied one\n",path,i,over);
            assert(!over);
        }
        for (unsigned i=0;i<8;i++) { free(direct[i]); direct[i]=NULL; }
    }
    // Dynamic resolution under an impossible target: it has to go down and keep presenting
    GuestIO io={.storage="/tmp/ps3nx2-labs",.frame=options,.poll=more,.unbounded=1,.budget=2000000000,.gpu=vulkan_screen,.rsx_thread=1,.gpu_scale=100,.gpu_fps=1000000};
    direct_frames=0; guest_run_io(path,NULL,&straight,&io); gpu_vulkan_screen=NULL;
    for (unsigned i=0;i<8;i++) { free(direct[i]); direct[i]=NULL; }
    assert(!straight.rsx_error[0] && direct_frames>100 && (straight.rsx.draws<straight.frames || (straight.scale_now<100 && straight.scale_changes>=2))); // TRIANGLE draws once and only flips afterwards
    unsigned frames=0,worst=0; double most=0;
    for (unsigned i=0;i<8;i++) if (kept[0][i] && kept[1][i]) {
        unsigned over=0;
        for (size_t k=0;k<(size_t)kept_w*kept_h*4;k++) if (k&3) { int e=kept[0][i][k]-kept[1][i][k]; if (abs(e)>4) ++over; if (abs(e)>(int)worst) worst=(unsigned)abs(e); }
        double share=100.*over/((double)kept_w*kept_h*3); if (share>most) most=share;
        ++frames; free(kept[0][i]); free(kept[1][i]); kept[0][i]=kept[1][i]=NULL;
    }
    printf("  %s on %s: %u frames compared, direct presentation identical, at most %.2f%% of bytes differ by more than 4\n",strrchr(path,'/')?strrchr(path,'/')+1:path,r[1].graphics,frames,most);
    assert(frames && most<1.5 && r[0].rsx.draws==r[1].rsx.draws);
}
// A program is fragile when the reference itself gives another picture after its inputs change by one part in four
// million, for instance because it reads the low half of a float as a number. No two implementations agree on those.
static int fragile(int vertex,unsigned round,unsigned limit,unsigned most) {
    uint32_t keep=seed;
    Side t[2]={side(0,0),side(0,0)};
    frame(t); vertex_program(t,8); vertex_layout(t,8);
    nudge=1;
    if (vertex) { combine(t); seed=0x7f4a7c15u*(round+1); random_vertex(t); both(t,0x1d94,0xf3); quad(t,8,.3f); }
    else { seed=0x9e3779b9u*(round+1); random_fragment(t,round); }
    nudge=0;
    Difference d=compare(t,limit);
    drop(t); drop(t+1); seed=keep;
    printf("    the reference changes %u bytes when its inputs move by 2^-22\n",d.over);
    return d.over>most;
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IOLBF,0);
    unsigned rounds=getenv("ROUNDS")?(unsigned)atoi(getenv("ROUNDS")):150;
    (void)digest;
    Side s[2]={side(0,0),side(1,100)};
    fixed_function(s);
    textures(s);
    frame(s); vertex_program(s,8); vertex_layout(s,8);
    unsigned failed=0,ran=0,weak=0;
    for (unsigned i=0;i<rounds;i++) {
        seed=0x9e3779b9u*(i+1);
        if (random_fragment(s,i)<0) continue;
        Difference d=compare(s,12); ++ran;
        if (d.over>W*H*4/50) { if (fragile(0,i,12,W*H*4/100)) { ++weak; continue; } ++failed; if (failed<4) { printf("  fragment %u: %u bytes, worst %u\n",i,d.over,d.worst); dump(s,"rsx_diff"); } }
    }
    printf("  %u random fragment programs, %u differ, %u fragile\n",ran,failed,weak);
    assert(ran>rounds/2 && failed<=ran/50);
    combine(s); failed=weak=0;
    for (unsigned i=0;i<rounds;i++) {
        seed=0x7f4a7c15u*(i+1);
        random_vertex(s); M(0x1d94,0xf3); quad(s,8,.3f);
        if (getenv("DUMP") && atoi(getenv("DUMP"))==(int)i) { list(s[0].x->vertex); for (unsigned c=0;c<8;c++) { const float *f=s[0].x->constant[c].v; printf("c%u %g %g %g %g\n",c,f[0],f[1],f[2],f[3]); } }
        Difference d=compare(s,16);
        if (d.over>W*H*4/20) { if (fragile(1,i,16,W*H*4/40)) { ++weak; continue; } ++failed; if (failed<4) { printf("  vertex %u: %u bytes, worst %u\n",i,d.over,d.worst); dump(s,"rsx_diff"); } }
    }
    printf("  %u random vertex programs, %u differ, %u fragile\n",rounds,failed,weak);
    assert(failed<=rounds/25);
    const GpuStats *g=rsx_gpu_stats(s[1].x);
    printf("  %llu GPU draws, %llu fallbacks (%s), %llu programs, %.1f ms generating them\n",(unsigned long long)g->draws,(unsigned long long)g->fallbacks,g->last_fallback,(unsigned long long)g->compiled,(double)g->compile_us/1000);
    drop(s); drop(s+1);
    // Twice the internal resolution gives a frame of that size and a faithful downscale.
    s[0]=side(0,0); s[1]=side(1,200);
    frame(s); vertex_program(s,2); vertex_layout(s,2); mov_color(s,0x40); quad(s,2,0);
    unsigned fw,fh; const uint8_t *f=rsx_gpu_frame(s[1].x,RSX_LOCAL,0,&fw,&fh);
    assert(!f || (fw==W && fh==H)); // small surfaces keep their size
    check(s,"scaled",6,100);
    drop(s); drop(s+1);
    for (int i=1;i<argc;i++) title(argv[i]);
    puts("PASS: GPU backend agrees with the reference rasterizer");
}
