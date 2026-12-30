// SPDX-License-Identifier: MIT
// Texture state, storage layouts, texel formats and reference filtering.
#include "rsx.h"
#include <math.h>
#include <string.h>
enum { B8=1,A1R5G5B5,A4R4G4B4,R5G6B5,A8R8G8B8,DXT1,DXT23,DXT45,G8B8=11,R6G5B5=15,D24=16,D24F,D16,D16F,X16,Y16X16,R5G5B5A1=23,F16X4=26,F32X4,F32X1,D1R5G5B5,D8R8G8B8,F16X2 };
static unsigned spread(unsigned v) { v=(v|v<<8)&0xff00ff; v=(v|v<<4)&0xf0f0f0f; v=(v|v<<2)&0x33333333; return (v|v<<1)&0x55555555; }
unsigned rsx_morton(unsigned x,unsigned y,unsigned w,unsigned h) { // low bits interleave, the longer side is appended
    unsigned least=w<h?w:h,shift=least>1?32-(unsigned)__builtin_clz(least-1):0,low=(1u<<shift)-1;
    return spread(x&low)|spread(y&low)<<1|(w>h?x>>shift:y>>shift)<<2*shift;
}
static unsigned morton3(unsigned x,unsigned y,unsigned z,unsigned w,unsigned h,unsigned d) {
    unsigned index=0,shift=0;
    for (unsigned bit=1;bit<w || bit<h || bit<d;bit<<=1) {
        if (bit<w) index|=(x&bit?1u:0)<<shift++;
        if (bit<h) index|=(y&bit?1u:0)<<shift++;
        if (bit<d) index|=(z&bit?1u:0)<<shift++;
    }
    return index;
}
static int compressed(unsigned f) { return f>=DXT1 && f<=DXT45; }
static unsigned texel_bytes(unsigned f) {
    switch (f) {
    case B8: return 1;
    case A1R5G5B5: case A4R4G4B4: case R5G6B5: case G8B8: case R6G5B5: case D16: case D16F: case X16: case R5G5B5A1: case D1R5G5B5: return 2;
    case A8R8G8B8: case D24: case D24F: case Y16X16: case F32X1: case D8R8G8B8: case F16X2: return 4;
    case F16X4: return 8;
    case F32X4: return 16;
    case DXT1: return 8;     // per block
    case DXT23: case DXT45: return 16;
    default: return 0;
    }
}
void rsx_level(const RsxTexture *t,unsigned level,unsigned slice,size_t *offset,unsigned *width,unsigned *height,unsigned *pitch) {
    size_t at=0,face=0;
    int block=compressed(t->format);
    unsigned w=t->width,h=t->height,d=t->depth,p=0;
    size_t want=0;
    for (unsigned l=0;l<t->levels;l++) {
        unsigned columns=block?(w+3)/4:w,rows=block?(h+3)/4:h;
        p=t->swizzled || !t->pitch?columns*t->bytes:t->pitch;
        if (l==level) { want=at; *width=w; *height=h; *pitch=p; }
        at+=(size_t)p*rows*d;
        w=w>1?w/2:1; h=h>1?h/2:1; d=d>1?d/2:1;
    }
    if (t->cube) face=(at+127)&~(size_t)127; // faces are aligned to 128 bytes
    else if (slice && !t->swizzled) want+=(size_t)*pitch*(block?(*height+3)/4:*height)*slice;
    *offset=want+(t->cube?face*slice:0);
}
RsxStatus rsx_texture(Rsx *s,unsigned unit,int vertex,RsxTexture *t) {
    const uint32_t *r=s->reg+((vertex?0x900:0x1a00)+32*unit)/4;
    uint32_t f=r[1],rect=r[6],control3=vertex?r[4]:s->reg[(0x1840+4*unit)/4];
    memset(t,0,sizeof *t);
    if (!(r[3]>>31)) return rsx_unsupported(s,"sampling a disabled texture unit",(uint32_t[]){unit,f,r[3],0});
    t->location=(f&3)==2?RSX_MAIN:RSX_LOCAL;
    if ((f&3)!=1 && (f&3)!=2) return rsx_unsupported(s,"texture location",(uint32_t[]){unit,f,0,0});
    t->cube=(f>>2)&1; t->border=!((f>>3)&1); t->dimension=(f>>4)&15;
    unsigned raw=(f>>8)&255;
    t->format=raw&0x1f; t->swizzled=!(raw&0x20); t->normalized=!(raw&0x40);
    t->levels=(f>>16)&0xffff;
    t->offset=r[0];
    t->width=rect>>16; t->height=t->dimension==1?1:rect&65535;
    t->depth=t->dimension==3?(control3>>20)&0xfff:1;
    if (!t->depth) t->depth=1;
    t->pitch=control3&0xfffff;
    t->wrap[0]=r[2]&15; t->wrap[1]=(r[2]>>8)&15; t->wrap[2]=(r[2]>>16)&15;
    t->srgb=(r[2]>>20)&15;
    t->control=r[3];
    t->min_lod=(float)((r[3]>>19)&0xfff)/256.f; t->max_lod=(float)((r[3]>>7)&0xfff)/256.f;
    t->remap=vertex?0xaae4:r[4];
    t->filter=r[5];
    int32_t bias=(int32_t)(r[5]<<19)>>19;
    t->bias=(float)bias/256.f;
    t->min=(r[5]>>16)&7; t->mag=(r[5]>>24)&7;
    t->border_color=r[7];
    if (vertex) { t->min=t->mag=1; t->bias=0; }
    if (!t->min) t->min=1;
    if (!t->mag) t->mag=1;
    t->bytes=texel_bytes(t->format);
    uint32_t info[]={unit,f,r[5],rect};
    if (!t->bytes) return rsx_unsupported(s,"texture format",info);
    if (t->min>7 || (t->mag!=1 && t->mag!=2 && t->mag!=4)) return rsx_unsupported(s,"texture filter",info);
    if (t->border) return rsx_unsupported(s,"texture border texels",info);
    if (!t->width || !t->height || t->width>4096 || t->height>4096 || t->depth>512) return RSX_FAULT;
    unsigned most=1;
    for (unsigned k=t->width>t->height?t->width:t->height;k>1;k/=2) ++most;
    if (!t->levels) t->levels=1;
    if (t->levels>most) t->levels=most;
    int block=compressed(t->format);
    if (block) { if (!t->swizzled && t->pitch<(t->width+3)/4*t->bytes) t->pitch=(t->width+3)/4*t->bytes; }
    else if (t->swizzled) {
        if ((t->width&(t->width-1)) || (t->height&(t->height-1))) return rsx_unsupported(s,"swizzled texture that is not a power of two",info);
    } else if (t->pitch<t->width*t->bytes) return RSX_FAULT;
    // The last row of a linear level may end before its pitch.
    size_t at; unsigned w,h,p;
    rsx_level(t,t->levels-1,(t->cube?6:1)-1,&at,&w,&h,&p);
    unsigned rows=block?(h+3)/4:h,columns=block?(w+3)/4:w,d=t->depth>>(t->levels-1); if (!d) d=1;
    t->size=at+(size_t)p*(rows*d-1)+(size_t)columns*t->bytes;
    t->data=rsx_at(s,t->location,t->offset,t->size);
    t->plain=t->format==A8R8G8B8 && !t->srgb && (!t->remap || (t->remap&0xffff)==0xaae4) && t->dimension==2 && !t->cube;
    if (t->plain) for (unsigned l=0;l<t->levels;l++) { size_t from; unsigned lw,lh,lp; rsx_level(t,l,0,&from,&lw,&lh,&lp); t->level_at[l]=(uint32_t)from; }
    return t->data?RSX_OK:RSX_FAULT;
}
static float unorm(unsigned v,unsigned most) { return (float)v/(float)most; }
static unsigned be16(const uint8_t *p) { return (unsigned)p[0]<<8|p[1]; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p)<<16|be16(p+2); }
static void block_texel(unsigned format,const uint8_t *b,unsigned x,unsigned y,float c[4]) {
    unsigned i=4*y+x;
    c[3]=1;
    if (format!=DXT1) {
        if (format==DXT23) c[3]=unorm(b[i/2]>>(4*(i&1))&15,15);
        else {
            unsigned a0=b[0],a1=b[1],code=0;
            uint64_t sel=0;
            for (unsigned k=0;k<6;k++) sel|=(uint64_t)b[2+k]<<(8*k);
            code=(unsigned)(sel>>(3*i))&7;
            unsigned v=code==0?a0:code==1?a1:a0>a1?((8-code)*a0+(code-1)*a1)/7:code<6?((6-code)*a0+(code-1)*a1)/5:code==6?0:255;
            c[3]=unorm(v,255);
        }
        b+=8;
    }
    unsigned c0=b[0]|b[1]<<8,c1=b[2]|b[3]<<8,code=b[4+y]>>(2*x)&3; // blocks keep little-endian order
    float a[3]={unorm(c0>>11,31),unorm(c0>>5&63,63),unorm(c0&31,31)},d[3]={unorm(c1>>11,31),unorm(c1>>5&63,63),unorm(c1&31,31)};
    int three=format==DXT1 && c0<=c1;
    for (unsigned k=0;k<3;k++) c[k]=code==0?a[k]:code==1?d[k]:three?(code==2?(a[k]+d[k])/2:0):code==2?(2*a[k]+d[k])/3:(a[k]+2*d[k])/3;
    if (three && code==3) c[3]=0;
}
static float linear(float c) { return c<=.04045f?c/12.92f:powf((c+.055f)/1.055f,2.4f); }
void rsx_texel(const RsxTexture *t,unsigned level,unsigned slice,unsigned x,unsigned y,float out[4]) {
    if (t->format==A8R8G8B8 && !level && !slice && !t->srgb && (!t->remap || (t->remap&0xffff)==0xaae4) && t->dimension==2) { // most texels read are these
        const uint8_t *p=t->data+(t->swizzled?(size_t)rsx_morton(x,y,t->width,t->height)*4:(size_t)y*(t->pitch?t->pitch:t->width*4)+4*(size_t)x);
        out[0]=unorm(p[1],255); out[1]=unorm(p[2],255); out[2]=unorm(p[3],255); out[3]=unorm(p[0],255);
        return;
    }
    size_t at; unsigned w=1,h=1,pitch=0;
    rsx_level(t,level,t->dimension==3?0:slice,&at,&w,&h,&pitch);
    float c[4]={0,0,0,1}; // red green blue alpha
    if (compressed(t->format)) {
        size_t skip=t->dimension==3?(size_t)pitch*((h+3)/4)*slice:0;
        block_texel(t->format,t->data+at+skip+(size_t)(y/4)*pitch+x/4*t->bytes,x&3,y&3,c);
    } else {
        const uint8_t *p;
        if (t->swizzled) {
            unsigned d=t->depth>>level; if (!d) d=1;
            p=t->data+at+(size_t)(t->dimension==3?morton3(x,y,slice,w,h,d):rsx_morton(x,y,w,h))*t->bytes;
        } else p=t->data+at+(t->dimension==3?(size_t)pitch*h*slice:0)+(size_t)y*pitch+x*t->bytes;
        unsigned v;
        switch (t->format) {
        case B8: c[0]=c[1]=c[2]=unorm(p[0],255); break;
        case A1R5G5B5: case D1R5G5B5: v=be16(p); c[0]=unorm(v>>10&31,31); c[1]=unorm(v>>5&31,31); c[2]=unorm(v&31,31); if (t->format==A1R5G5B5) c[3]=(float)(v>>15); break;
        case R5G5B5A1: v=be16(p); c[0]=unorm(v>>11,31); c[1]=unorm(v>>6&31,31); c[2]=unorm(v>>1&31,31); c[3]=(float)(v&1); break;
        case A4R4G4B4: v=be16(p); c[3]=unorm(v>>12,15); c[0]=unorm(v>>8&15,15); c[1]=unorm(v>>4&15,15); c[2]=unorm(v&15,15); break;
        case R5G6B5: v=be16(p); c[0]=unorm(v>>11,31); c[1]=unorm(v>>5&63,63); c[2]=unorm(v&31,31); break;
        case R6G5B5: v=be16(p); c[0]=unorm(v>>10,63); c[1]=unorm(v>>5&31,31); c[2]=unorm(v&31,31); break;
        case A8R8G8B8: c[3]=unorm(p[0],255); /* fall through */
        case D8R8G8B8: c[0]=unorm(p[1],255); c[1]=unorm(p[2],255); c[2]=unorm(p[3],255); break;
        case G8B8: c[3]=c[1]=unorm(p[0],255); c[0]=c[2]=unorm(p[1],255); break;
        case D24: c[0]=c[1]=c[2]=c[3]=(float)(be32(p)>>8)/16777215.f; break;
        case D24F: { v=be32(p)>>8; float f=rsx_f(v?(v<<7)+0:0); c[0]=c[1]=c[2]=c[3]=f; break; }
        case D16: c[0]=c[1]=c[2]=c[3]=unorm(be16(p),65535); break;
        case D16F: c[0]=c[1]=c[2]=c[3]=rsx_unhalf((uint16_t)be16(p)); break;
        case X16: c[3]=c[1]=unorm(be16(p),65535); c[0]=c[2]=1; break;
        case Y16X16: c[3]=c[1]=unorm(be16(p),65535); c[0]=c[2]=unorm(be16(p+2),65535); break;
        case F16X2: c[3]=c[1]=rsx_unhalf((uint16_t)be16(p+2)); c[0]=c[2]=rsx_unhalf((uint16_t)be16(p)); break;
        case F16X4: c[3]=rsx_unhalf((uint16_t)be16(p)); c[2]=rsx_unhalf((uint16_t)be16(p+2)); c[1]=rsx_unhalf((uint16_t)be16(p+4)); c[0]=rsx_unhalf((uint16_t)be16(p+6)); break;
        case F32X4: c[3]=rsx_f(be32(p)); c[2]=rsx_f(be32(p+4)); c[1]=rsx_f(be32(p+8)); c[0]=rsx_f(be32(p+12)); break;
        case F32X1: c[0]=c[1]=c[2]=c[3]=rsx_f(be32(p)); break;
        }
    }
    if (t->srgb) { if (t->srgb&1) c[0]=linear(c[0]); if (t->srgb&2) c[1]=linear(c[1]); if (t->srgb&4) c[2]=linear(c[2]); }
    if (!t->remap || (t->remap&0xffff)==0xaae4) { memcpy(out,c,16); return; }
    // Remap fields run alpha, red, green, blue from the low bits.
    static const uint8_t order[]={3,0,1,2};
    for (unsigned i=0;i<4;i++) {
        unsigned kind=t->remap>>(8+2*i)&3,from=t->remap>>(2*i)&3;
        out[order[i]]=kind==0?0:kind==1?1:c[order[from]];
    }
}
// Returns -1 when the border color applies.
static int wrapped(int i,int n,unsigned mode) {
    switch (mode) {
    case 1: case 0: i%=n; return i<0?i+n:i;
    case 2: { int k=i%(2*n); if (k<0) k+=2*n; return k<n?k:2*n-1-k; }
    case 4: return i<0 || i>=n?-1:i;
    case 6: case 8: case 7: i=i<0?-1-i:i; return i>=n?n-1:i; // mirror once
    default: return i<0?0:i>=n?n-1:i;
    }
}
static void fetch(const RsxTexture *t,unsigned level,int x,int y,int z,int w,int h,int d,float out[4]) {
    x=wrapped(x,w,t->wrap[0]); y=wrapped(y,h,t->wrap[1]);
    if (t->dimension==3) z=wrapped(z,d,t->wrap[2]);
    if (x<0 || y<0 || z<0) {
        uint32_t b=t->border_color; // ARGB
        out[0]=unorm(b>>16&255,255); out[1]=unorm(b>>8&255,255); out[2]=unorm(b&255,255); out[3]=unorm(b>>24,255);
        return;
    }
    rsx_texel(t,level,(unsigned)z,(unsigned)x,(unsigned)y,out);
}
typedef float V4 __attribute__((vector_size(16)));
typedef int32_t I4 __attribute__((vector_size(16)));
static inline V4 plain_texel(const uint8_t *p) { return __builtin_convertvector(((I4){p[1],p[2],p[3],p[0]}),V4)/255.f; }
static inline int around(int i,int n,unsigned mode) { return i>=0 && i<n?i:wrapped(i,n,mode); }
// Same result as the general path below.
static int sample_plain(const RsxTexture *t,unsigned level,float u,float v,int w,int h,float out[4]) {
    float fu=floorf(u-.5f),fv=floorf(v-.5f),a=u-.5f-fu,b=v-.5f-fv;
    int x0=around((int)fu,w,t->wrap[0]),x1=around((int)fu+1,w,t->wrap[0]),y0=around((int)fv,h,t->wrap[1]),y1=around((int)fv+1,h,t->wrap[1]);
    if ((x0|x1|y0|y1)<0) return 0; // border
    const uint8_t *p=t->data+t->level_at[level],*q[4];
    if (t->swizzled) {
        q[0]=p+4*(size_t)rsx_morton((unsigned)x0,(unsigned)y0,(unsigned)w,(unsigned)h); q[1]=p+4*(size_t)rsx_morton((unsigned)x1,(unsigned)y0,(unsigned)w,(unsigned)h);
        q[2]=p+4*(size_t)rsx_morton((unsigned)x0,(unsigned)y1,(unsigned)w,(unsigned)h); q[3]=p+4*(size_t)rsx_morton((unsigned)x1,(unsigned)y1,(unsigned)w,(unsigned)h);
    } else {
        size_t pitch=t->pitch?t->pitch:(size_t)w*4; const uint8_t *r0=p+(size_t)y0*pitch,*r1=p+(size_t)y1*pitch;
        q[0]=r0+4*(size_t)x0; q[1]=r0+4*(size_t)x1; q[2]=r1+4*(size_t)x0; q[3]=r1+4*(size_t)x1;
    }
    V4 sum=plain_texel(q[0])*((1-a)*(1-b)); sum+=plain_texel(q[1])*(a*(1-b)); sum+=plain_texel(q[2])*((1-a)*b); sum+=plain_texel(q[3])*(a*b);
    memcpy(out,&sum,16);
    return 1;
}
static void sample_level(const RsxTexture *t,unsigned level,const float in[3],unsigned face,int filter,float out[4]) {
    int w=(int)(t->width>>level),h=(int)(t->height>>level),d=(int)(t->depth>>level);
    if (!w) w=1;
    if (!h) h=1;
    if (!d) d=1;
    int volume=t->dimension==3;
    float u=in[0]*(t->normalized?(float)w:1),v=in[1]*(t->normalized?(float)h:1),r=volume?in[2]*(float)d:0;
    if (!(fabsf(u)<1e9f)) u=0;
    if (!(fabsf(v)<1e9f)) v=0;
    if (!(fabsf(r)<1e9f)) r=0;
    if (!filter) { fetch(t,level,(int)floorf(u),(int)floorf(v),volume?(int)floorf(r):(int)face,w,h,d,out); return; }
    if (t->plain && sample_plain(t,level,u,v,w,h,out)) return;
    float fu=floorf(u-.5f),fv=floorf(v-.5f),fr=volume?floorf(r-.5f):0,a=u-.5f-fu,b=v-.5f-fv,c=volume?r-.5f-fr:0;
    for (unsigned i=0;i<4;i++) out[i]=0;
    for (int k=0;k<(volume?8:4);k++) {
        float p[4],weight=(k&1?a:1-a)*(k&2?b:1-b)*(volume?(k&4?c:1-c):1);
        if (weight==0) continue;
        fetch(t,level,(int)fu+(k&1),(int)fv+(k>>1&1),volume?(int)fr+(k>>2&1):(int)face,w,h,d,p);
        for (unsigned i=0;i<4;i++) out[i]+=p[i]*weight;
    }
}
void rsx_sample(const RsxTexture *t,const float in[4],float lod,float out[4]) {
    float c[3]={in[0],in[1],in[2]};
    unsigned face=0;
    if (t->cube) {
        float x=in[0],y=in[1],z=in[2],ax=fabsf(x),ay=fabsf(y),az=fabsf(z),m,s,q;
        if (ax>=ay && ax>=az) { face=x<0; m=ax; s=x<0?z:-z; q=-y; }
        else if (ay>=az) { face=2+(y<0); m=ay; s=x; q=y<0?-z:z; }
        else { face=4+(z<0); m=az; s=z<0?-x:x; q=-y; }
        if (m==0) m=1;
        c[0]=(s/m+1)/2; c[1]=(q/m+1)/2;
    }
    lod+=t->bias;
    if (t->max_lod>0 || t->min_lod>0) { if (lod<t->min_lod) lod=t->min_lod; if (lod>t->max_lod) lod=t->max_lod; }
    if (!(lod>0)) { sample_level(t,0,c,face,t->mag!=1,out); return; } // also NaN
    // min: 1 nearest, 2 linear, 3 nearest-nearest, 4 linear-nearest, 5 nearest-linear, 6 linear-linear, 7 convolution
    int filter=t->min==2 || t->min==4 || t->min>=6;
    if (t->min<=2 || t->levels==1) { sample_level(t,0,c,face,filter,out); return; }
    float top=(float)(t->levels-1);
    if (lod>top) lod=top;
    if (t->min<=4) { sample_level(t,(unsigned)(lod+.5f)>(unsigned)top?(unsigned)top:(unsigned)(lod+.5f),c,face,filter,out); return; }
    unsigned l=(unsigned)lod;
    float f=lod-(float)l,b[4];
    sample_level(t,l,c,face,filter,out);
    if (f>0 && l+1<t->levels) { sample_level(t,l+1,c,face,filter,b); for (unsigned i=0;i<4;i++) out[i]+=(b[i]-out[i])*f; }
}
