// SPDX-License-Identifier: MIT
// One normalized 2D sampler. All offsets are relative to the selected RSX region.
static const uint8_t *rsx_data(Ppu *cpu,Session *s,unsigned main,uint64_t off,unsigned bytes) {
    unsigned limit=main?s->io_size:VRAM;
    if (off>limit || bytes>limit-off) return NULL;
    return cpu->memory+(main?s->io_base:(VIDEO+s->extra))+off;
}
typedef struct {
    const uint8_t *data;
    unsigned w,h,pitch,u,v,linear,format,bytes,swizzled;
} Sampler;
static PpuStatus sampler(Ppu *cpu,Session *s,Sampler *t) {
    Geometry *g=&s->geo;
    unsigned fmt=g->tex[1],loc=fmt&3;
    if ((loc!=1 && loc!=2) || (fmt&~0xff0bu)!=0x10020 || !(g->tex[3]>>31) ||
        (g->tex[4] && g->tex[4]!=0xaae4) || (g->tex_pitch>>20)>1) return PPU_UNSUPPORTED;
    t->format=(fmt>>8)&0xdf;
    if (t->format<0x82 || (t->format>0x85 && t->format!=0x9e)) return PPU_UNSUPPORTED;
    t->bytes=t->format>=0x85?4:2;
    t->swizzled=!(fmt&0x2000);
    t->w=g->tex[6]>>16;
    t->h=g->tex[6]&65535;
    t->pitch=g->tex_pitch&65535;
    t->u=g->tex[2]&15;
    t->v=(g->tex[2]>>8)&15;
    unsigned min=(g->tex[5]>>16)&7,mag=(g->tex[5]>>24)&7;
    if ((min!=1 && min!=2) || mag!=min || (t->u!=1 && t->u!=3) ||
        (t->v!=1 && t->v!=3)) return PPU_UNSUPPORTED;
    t->linear=min==2;
    if (t->swizzled) {
        if ((t->w&(t->w-1)) || (t->h&(t->h-1))) return PPU_UNSUPPORTED;
        t->pitch=t->w*t->bytes;
    }
    if (!t->w || !t->h || t->w>4096 || t->h>4096 || t->pitch<t->bytes*t->w) return PPU_BAD_ADDRESS;
    t->data=rsx_data(cpu,s,loc==2,g->tex[0],(t->h-1)*t->pitch+t->bytes*t->w);
    return t->data?PPU_OK:PPU_BAD_ADDRESS;
}
static unsigned tex_index(int i,unsigned size,unsigned mode) {
    if (mode==1) return (unsigned)((i%(int)size+(int)size)%(int)size);
    return i<0?0:(unsigned)i>=size?size-1:(unsigned)i;
}
// Interleave the shared low bits, then append the longer dimension.
static unsigned morton_offset(unsigned x,unsigned y,unsigned w,unsigned h) {
    unsigned index=0,shift=0;
    for (unsigned bit=1;bit<w || bit<h;bit<<=1) {
        if (bit<w) index|=!!(x&bit)<<shift++;
        if (bit<h) index|=!!(y&bit)<<shift++;
    }
    return index;
}
static void fetch_texel(const Sampler *t,unsigned x,unsigned y,uint8_t out[4]) {
    const uint8_t *p=t->data+(t->swizzled?
        morton_offset(x,y,t->w,t->h)*t->bytes:y*t->pitch+x*t->bytes);
    if (t->bytes==4) {
        memcpy(out,p,4);
        if (t->format==0x9e) out[0]=255;
        return;
    }
    unsigned v=(unsigned)p[0]*256+p[1];
    if (t->format==0x83) {
        for (unsigned k=0;k<4;k++) out[k]=((v>>(12-4*k))&15)*17;
        return;
    }
    unsigned six=t->format==0x84;
    unsigned red=(v>>(10+six))&31,green=(v>>5)&(six?63:31),blue=v&31;
    out[0]=six || (v&32768)?255:0;
    out[1]=(red<<3)|(red>>2);
    out[2]=six?(green<<2)|(green>>4):(green<<3)|(green>>2);
    out[3]=(blue<<3)|(blue>>2);
}
static void sample_texture(const Sampler *t,double u,double v,uint8_t *out) {
    double x=u*t->w-(t->linear?.5:0),y=v*t->h-(t->linear?.5:0);
    int ix=(int)x,iy=(int)y;
    ix-=x<ix; iy-=y<iy;
    unsigned x0=tex_index(ix,t->w,t->u),y0=tex_index(iy,t->h,t->v);
    if (!t->linear) { fetch_texel(t,x0,y0,out); return; }
    unsigned x1=tex_index(ix+1,t->w,t->u),y1=tex_index(iy+1,t->h,t->v);
    uint8_t p[4][4];
    fetch_texel(t,x0,y0,p[0]); fetch_texel(t,x1,y0,p[1]);
    fetch_texel(t,x0,y1,p[2]); fetch_texel(t,x1,y1,p[3]);
    double a=x-ix,b=y-iy;
    for (unsigned k=0;k<4;k++) {
        double top=p[0][k]*(1-a)+p[1][k]*a;
        double bottom=p[2][k]*(1-a)+p[3][k]*a;
        out[k]=(uint8_t)(top*(1-b)+bottom*b+.5);
    }
}
