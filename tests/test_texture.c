// SPDX-License-Identifier: MIT
// Texture decoding and filtering, blending, vertex math and gcm address helpers,
// independently of ELF loading and command parsing.
#include "../source/guest.c"
#include <assert.h>
static void check(const uint8_t *p,unsigned a,unsigned r,unsigned g,unsigned b) { assert(p[0]==a && p[1]==r && p[2]==g && p[3]==b); }
static void sampled(Rsx *x,double u,double v,uint8_t out[4]) {
    RsxTexture t;
    assert(rsx_texture(x,0,0,&t)==RSX_OK);
    float c[4]={(float)u,(float)v,0,1},rgba[4];
    rsx_sample(&t,c,0,rgba);
    rsx_pack_color(8,rgba,out);
}
static void test_mapping(void) {
    Ppu c;
    static Session s;
    GuestThread *threads=calloc(THREADS,sizeof *threads);
    static GuestReport report;
    s.threads=threads; s.report=&report;
    s.map=guest_map_create();
    ppu_init(&c,NULL,0,0);
    c.map=s.map; c.user=&s;
    threads[0].cpu=c;
    assert(guest_map_add(s.map,0x100000,0x100000) && guest_map_add(s.map,VENEER_BASE,VENEER_SIZE));
    c.gpr[11]=GCM_INIT; c.gpr[3]=0x100100; c.gpr[4]=65536; c.gpr[5]=0x100000; c.gpr[6]=0x100000;
    assert(!display_call(&c,&s) && !c.gpr[3] && get32(&c,0x100100)==CONTEXT);
    s.current_display=6;
    #define CALL(id,a,b) (c.gpr[11]=(id),c.gpr[3]=(a),c.gpr[4]=(b),display_call(&c,&s))
    assert(!CALL(GCM_TO_OFFSET,0x100023,0x100004) && !c.gpr[3] && get32(&c,0x100004)==35);
    assert(!CALL(GCM_TO_ADDRESS,35,0x100004) && !c.gpr[3] && get32(&c,0x100004)==0x100023);
    assert(!CALL(GCM_TO_ADDRESS,0x100000,0x100004) && c.gpr[3]==0x802100ffu);
    assert(!CALL(GCM_TO_OFFSET,VIDEO+VRAM-1,0x100004) && get32(&c,0x100004)==VRAM-1);
    assert(!CALL(GCM_CURRENT,0x1000ff,0) && *ppu_at(&c,0x1000ff,1)==6);
    assert(!CALL(H_CELLGCMGETOFFSETTABLE,0x100010,0) && ppu_at(&c,get32(&c,0x100010)+2,2)[1]==0);
    assert(guest_map_add(s.map,0x20000000,0x200000));
    c.gpr[5]=0x100004;
    assert(!CALL(H_CELLGCMMAPMAINMEMORY,0x20000000,0x200000) && !c.gpr[3] && get32(&c,0x100004)==0x100000);
    assert(!CALL(GCM_TO_OFFSET,0x20123456,0x100004) && get32(&c,0x100004)==0x223456);
    assert(rsx_at(s.rsx,RSX_MAIN,0x1ffff0,64)==guest_map_at(s.map,0x200ffff0,64)); // spans two I/O pages
    assert(!rsx_at(s.rsx,RSX_MAIN,0xffff0,64)); // contiguous offsets, separate memory
    assert(!CALL(H_CELLGCMUNMAPIOADDRESS,0x100000,0) && !c.gpr[3] && !CALL(GCM_TO_OFFSET,0x20123456,0x100004) && c.gpr[3]==0x802100ffu);
    assert(!CALL(H_CELLGCMGETTILEDPITCHSIZE,1281*4,0) && c.gpr[3]==0x1800);
    s.pad_ready=7;
    c.gpr[11]=PAD_INFO2; c.gpr[3]=0x1fffe8;
    assert(pad_call(&c,&s)==PPU_BAD_ADDRESS);
    c.gpr[3]=0x100084;
    assert(!pad_call(&c,&s) && get32(&c,0x100084)==7 && get32(&c,0x100088)==1 && get32(&c,0x100090)&1);
    rsx_destroy(s.rsx); guest_map_destroy(s.map); free(threads);
}
// Runs one vertex instruction: destination R0, sources from constants 0 to 2 through inputs.
static RsxVec vertex_op(unsigned vec,unsigned sca,RsxVec a,RsxVec b,RsxVec c) {
    static RsxProgram p;
    const unsigned xyzw=0x1b;
    // v0, R1 and R2 hold the operands: MOV R1,c[0] and MOV R2,c[1] first.
    uint32_t w[12]={1u<<15|0x1c6c,1u<<22|(0<<12)|((xyzw<<8|3)>>9),(uint32_t)((xyzw<<8|3)&511)<<23,15u<<13|31u<<2|63u<<7,
        2u<<15|0x1c6c,1u<<22|(1<<12)|((xyzw<<8|3)>>9),(uint32_t)((xyzw<<8|3)&511)<<23,15u<<13|31u<<2|63u<<7,
        0,0,0,0};
    uint32_t s0=xyzw<<8|2,s1=xyzw<<8|1<<2|1,s2=xyzw<<8|2<<2|1;
    w[8]=(vec?0:63u)<<15|0x1c6c; w[9]=sca<<27|vec<<22|s0>>9; w[10]=(s0&511)<<23|s1<<6|s2>>11; w[11]=(s2&2047)<<21|(sca?15u<<17:15u<<13)|(sca?0:63u)<<7|31u<<2|1;
    assert(rsx_decode_vertex(&p,w,12,0));
    // expose R0 through an output
    p.inst[p.count-1].output=1;
    RsxVec in[16]={a},k[512]={b,c},out[16];
    RsxVertexEnv e={.input=in,.constant=k};
    assert(rsx_run_vertex(&p,&e,out));
    return out[1];
}
static void test_vertex_math(void) {
    RsxVec a={{-2.25f,2.25f,0,1}},b={{2,2,2,2}},c={{1,1,1,1}},r;
    r=vertex_op(14,0,a,b,c); assert(r.v[0]==.75f && r.v[1]==.25f);
    r=vertex_op(4,0,r,b,c); assert(r.v[0]==2.5f && r.v[1]==1.5f);
    r=vertex_op(3,0,a,b,c); assert(r.v[0]==-1.25f && r.v[3]==2);          // ADD reads the third port
    r=vertex_op(11,0,r,b,c); assert(r.v[0]==1 && r.v[1]==0);
    r=vertex_op(6,0,(RsxVec){{0,1,1,9}},b,c); assert(r.v[3]==6);           // DPH
    r=vertex_op(0,2,a,b,(RsxVec){{4,0,0,0}}); assert(r.v[0]==.25f && r.v[3]==.25f); // RCP
    r=vertex_op(0,7,a,b,(RsxVec){{.5f,.5f,0,2}}); assert(r.v[0]==1 && r.v[1]==.5f && r.v[2]==.25f && r.v[3]==1); // LIT
    static RsxProgram p;
    uint32_t bad[4]={0x1c6c,24u<<22,0,1};
    assert(!rsx_decode_vertex(&p,bad,4,0) && p.error);
}
int main(void) {
    test_mapping();
    test_vertex_math();
    Rsx *x=rsx_create();
    assert(x);
    uint8_t *ram=calloc(1,65536);
    static const uint8_t first[]={0xfc,0,0x0f,0x0f,0x07,0xe0,0,0};
    memcpy(ram,first,8);
    x->vram=ram; x->vram_size=65536;
    uint32_t *t=x->reg+0x1a00/4;
    #define SET(i,v) (t[i]=(v))
    SET(2,0x30303); SET(3,0x80000000); SET(4,0); SET(5,0x01010000); SET(6,0x20002); x->reg[0x1840/4]=4;
    uint8_t out[4];
    SET(1,0x1a229); // A1R5G5B5
    sampled(x,-1,0,out); check(out,255,255,0,0);
    sampled(x,0,1,out); assert(out[0]==0);
    SET(1,0x1a329); // A4R4G4B4
    sampled(x,1,0,out); check(out,0,255,0,255);
    SET(1,0x1a429); SET(2,0x10101); // R5G6B5, wrap
    sampled(x,1,-.5,out); check(out,255,0,255,0);
    SET(1,0x18529); SET(6,0x40002); SET(5,0x02020000); // swizzled A8R8G8B8, bilinear
    for (unsigned i=0;i<8;i++) memset(ram+4*i,(int)i*20,4);
    sampled(x,.375,.75,out); check(out,60,60,60,60);
    sampled(x,.5,.5,out); check(out,70,70,70,70);
    SET(1,0x19e29);
    sampled(x,.125,.75,out); check(out,255,40,40,40);
    SET(4,0xaa1b); // reversed channels
    sampled(x,.125,.75,out); check(out,40,40,40,255);
    SET(4,0); SET(6,0x30002);
    RsxTexture bad;
    assert(rsx_texture(x,0,0,&bad)==RSX_UNSUPPORTED);
    // DXT1: two colors and their thirds. DXT45 alpha ramp.
    static const uint8_t dxt1[]={0x00,0xf8,0x1f,0x00,0xe4,0xe4,0xe4,0xe4};
    memcpy(ram,dxt1,8);
    SET(1,0x18629); SET(5,0x01010000); SET(6,0x40004); SET(2,0x30303);
    sampled(x,.1,.1,out); check(out,255,255,0,0);
    sampled(x,.4,.1,out); check(out,255,0,0,255);
    sampled(x,.6,.1,out); check(out,255,170,0,85);
    static const uint8_t dxt5[]={255,0,0x88,0xc6,0xfa,0x88,0xc6,0xfa,0x00,0xf8,0x1f,0x00,0,0,0,0};
    memcpy(ram,dxt5,16);
    SET(1,0x18829);
    sampled(x,.1,.1,out); assert(out[0]==255);
    sampled(x,.4,.1,out); assert(out[0]==0);
    // Mipmaps: level one of a 4x4 linear texture is another color.
    for (unsigned i=0;i<16;i++) memset(ram+4*i,200,4);
    for (unsigned i=0;i<32;i+=4) memset(ram+64+i,50,4);
    SET(1,0x2a529); SET(5,0x01030000); x->reg[0x1840/4]=16;
    RsxTexture m; float c0[4]={.5f,.5f,0,1},rgba[4];
    assert(rsx_texture(x,0,0,&m)==RSX_OK && m.levels==2 && m.size==16*4+16+8);
    rsx_sample(&m,c0,0,rgba); assert(fabsf(rgba[0]-200/255.f)<1e-6f);
    rsx_sample(&m,c0,1,rgba); assert(fabsf(rgba[0]-50/255.f)<1e-6f);
    // Half floats
    for (unsigned h=0;h<65536;h++) { float f=rsx_unhalf((uint16_t)h); if (f==f) assert(rsx_half(f)==h); }
    rsx_destroy(x);
    puts("PASS: packed, block and mipmapped textures, Morton layout, wrap, filtering, remap, vertex math and I/O mapping");
}
