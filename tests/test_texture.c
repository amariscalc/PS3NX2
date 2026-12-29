// SPDX-License-Identifier: MIT
// Test the internal pixel pipeline independently of ELF and command parsing.
#include "../source/guest.c"
#include <assert.h>

static void check(const uint8_t *p,unsigned a,unsigned r,unsigned g,unsigned b) {
    assert(p[0]==a && p[1]==r && p[2]==g && p[3]==b);
}
static void test_mapping(void) {
    Ppu c;
    uint8_t ram[256]={0};
    ppu_init(&c,ram,sizeof ram,0);
    static Session s;
    s=(Session){.io_base=0x100000,.io_size=4096,.current_display=6};
    uint32_t v;
    c.gpr[11]=GCM_TO_OFFSET;
    c.gpr[3]=0x100023;
    c.gpr[4]=4;
    assert(!display_call(&c,&s) && !c.gpr[3]);
    assert(!ppu_read32(&c,4,&v) && v==35);
    c.gpr[11]=GCM_TO_ADDRESS;
    c.gpr[3]=v;
    ram[8]=42;
    assert(!display_call(&c,&s) && !c.gpr[3]);
    assert(!ppu_read32(&c,4,&v) && v==0x100023 && ram[8]==42);
    c.gpr[3]=4096;
    assert(!display_call(&c,&s) && c.gpr[3]==0x802100ffu);
    c.gpr[11]=GCM_TO_OFFSET;
    c.gpr[3]=VIDEO+VRAM-1;
    assert(!display_call(&c,&s) && !ppu_read32(&c,4,&v) && v==VRAM-1);
    c.gpr[11]=GCM_CURRENT;
    c.gpr[3]=255;
    assert(!display_call(&c,&s) && ram[255]==6);
    c.gpr[11]=PAD_INFO2;
    c.gpr[3]=136;
    s.pad_ready=7;
    assert(display_call(&c,&s)==PPU_BAD_ADDRESS);
    c.gpr[3]=132;
    assert(!display_call(&c,&s) && ram[135]==7 && ram[139]==1 && ram[147]==1);
}
static void test_vertex_math(void) {
    double a[]={-2.25,2.25,0,1},b[]={2,2,2,2},c[]={1,1,1,1};
    assert(vector_op(14,a,b,c) && a[0]==.75 && a[1]==.25);
    assert(vector_op(4,a,b,c) && a[0]==2.5 && a[1]==1.5);
    assert(vector_op(11,a,b,c) && a[0]==0 && a[1]==1);
    assert(vector_op(6,a,b,c) && a[3]==6);
    assert(!vector_op(13,a,b,c));
    VertexTemps temps={0};
    Geometry g={0};
    assert(!vector_source(&g,&temps,0x1b01,0,0,0,a));
    temps.valid[0]=15;
    temps.r[0][0]=-3;
    assert(vector_source(&g,&temps,0x11b01,0,0,1,a) && a[0]==-3);
}
int main(void) {
    test_mapping();
    test_vertex_math();
    uint8_t ram[64]={0xfc,0,0x0f,0x0f,0x07,0xe0,0,0};
    Ppu cpu;
    ppu_init(&cpu,ram,sizeof ram,0);
    static Session s;
    s.io_size=sizeof ram;
    s.vram=ram;
    Geometry *g=&s.geo;
    g->tex[2]=0x30303;
    g->tex[3]=0x80000000;
    g->tex[5]=0x01010000;
    g->tex[6]=0x20002;
    g->tex_pitch=4;
    Sampler t;
    uint8_t out[4];
    g->tex[1]=0x1a22a;
    assert(sampler(&cpu,&s,&t)==PPU_OK);
    sample_texture(&t,-1,0,out);
    check(out,255,255,0,0);
    sample_texture(&t,0,1,out);
    assert(out[0]==0);
    g->tex[1]=0x1a32a;
    assert(sampler(&cpu,&s,&t)==PPU_OK);
    sample_texture(&t,1,0,out);
    check(out,0,255,0,255);
    g->tex[1]=0x1a42a;
    g->tex[2]=0x10101;
    assert(sampler(&cpu,&s,&t)==PPU_OK);
    sample_texture(&t,1,-.5,out);
    check(out,255,0,255,0);
    g->tex[1]=0x1852a;
    g->tex[6]=0x40002;
    g->tex[5]=0x02020000;
    for (unsigned i=0;i<8;i++) memset(ram+4*i,i*20,4);
    assert(sampler(&cpu,&s,&t)==PPU_OK);
    sample_texture(&t,.375,.75,out);
    check(out,60,60,60,60);
    sample_texture(&t,.5,.5,out);
    check(out,70,70,70,70);
    g->tex[1]=0x19e2a;
    assert(sampler(&cpu,&s,&t)==PPU_OK);
    sample_texture(&t,.125,.75,out);
    check(out,255,40,40,40);
    g->tex[6]=0x30002;
    assert(sampler(&cpu,&s,&t)==PPU_UNSUPPORTED);
    g->mask=0x01010101;
    g->blend=1;
    g->sf=0x10302;
    g->df=0x303;
    uint8_t dst[]={255,0,0,255},src[]={128,255,0,0};
    write_color(g,dst,src);
    check(dst,128,128,0,127);
    g->mask=0x00000100;
    g->sf=g->df=1;
    src[2]=200;
    dst[2]=100;
    write_color(g,dst,src);
    check(dst,128,128,255,127);
    puts("PASS: packed formats, rectangular Morton layout, wrap, clamp, bilinear filtering and blending");
}
