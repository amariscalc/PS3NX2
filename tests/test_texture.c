// SPDX-License-Identifier: MIT
// Test the internal pixel pipeline independently of ELF and command parsing.
#include "../source/guest.c"
#include <assert.h>

static void check(const uint8_t *p,unsigned a,unsigned r,unsigned g,unsigned b) {
    assert(p[0]==a && p[1]==r && p[2]==g && p[3]==b);
}
int main(void) {
    uint8_t ram[64]={0xfc,0,0x0f,0x0f,0x07,0xe0,0,0};
    Ppu cpu;
    ppu_init(&cpu,ram,sizeof ram,0);
    Session s={.io_size=sizeof ram};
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
