// SPDX-License-Identifier: MIT
// Reference rasterizer. Runs the real vertex and fragment microcode, with
// perspective interpolation, depth, stencil, blending and multiple targets.
#include "rsx.h"
#include "platform.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define R(m) (s->reg[(m)>>2])
static unsigned be16(const uint8_t *p) { return (unsigned)p[0]<<8|p[1]; }
static void put16(uint8_t *p,unsigned v) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p)<<16|be16(p+2); }
static void put32(uint8_t *p,uint32_t v) { put16(p,v>>16); put16(p+2,v&65535); }
static float clamp01(float v) { return v>=0?(v<=1?v:1):0; }
static uint32_t raw(float f) { uint32_t v; memcpy(&v,&f,4); return v; }

static unsigned color_bytes(unsigned f) {
    static const uint8_t n[]={0,2,2,2,4,4,0,0,4,1,2,8,16,4,4,4,4};
    return f<sizeof n?n[f]:0;
}
void rsx_pack_color(unsigned format,const float c[4],uint8_t *p) {
    unsigned q[4];
    for (unsigned i=0;i<4;i++) q[i]=(unsigned)(clamp01(c[i])*255+.5f);
    switch (format) {
    case 1: case 2: put16(p,(format==2?0x8000u:0)|(unsigned)(clamp01(c[0])*31+.5f)<<10|(unsigned)(clamp01(c[1])*31+.5f)<<5|(unsigned)(clamp01(c[2])*31+.5f)); break;
    case 3: put16(p,(unsigned)(clamp01(c[0])*31+.5f)<<11|(unsigned)(clamp01(c[1])*63+.5f)<<5|(unsigned)(clamp01(c[2])*31+.5f)); break;
    case 4: case 5: case 8: p[0]=(uint8_t)(format==8?q[3]:format==5?255:0); p[1]=(uint8_t)q[0]; p[2]=(uint8_t)q[1]; p[3]=(uint8_t)q[2]; break;
    case 9: p[0]=(uint8_t)q[2]; break;
    case 10: p[0]=(uint8_t)q[1]; p[1]=(uint8_t)q[2]; break;
    case 11: put16(p,rsx_half(c[3])); put16(p+2,rsx_half(c[2])); put16(p+4,rsx_half(c[1])); put16(p+6,rsx_half(c[0])); break;
    case 12: put32(p,raw(c[3])); put32(p+4,raw(c[2])); put32(p+8,raw(c[1])); put32(p+12,raw(c[0])); break;
    case 13: put32(p,raw(c[0])); break;
    case 14: case 15: case 16: p[0]=(uint8_t)(format==16?q[3]:format==15?255:0); p[1]=(uint8_t)q[2]; p[2]=(uint8_t)q[1]; p[3]=(uint8_t)q[0]; break;
    }
}
void rsx_unpack_color(unsigned format,const uint8_t *p,float c[4]) {
    c[3]=1;
    unsigned v;
    switch (format) {
    case 1: case 2: v=be16(p); c[0]=(float)(v>>10&31)/31; c[1]=(float)(v>>5&31)/31; c[2]=(float)(v&31)/31; break;
    case 3: v=be16(p); c[0]=(float)(v>>11)/31; c[1]=(float)(v>>5&63)/63; c[2]=(float)(v&31)/31; break;
    case 4: case 5: case 8: c[0]=p[1]/255.f; c[1]=p[2]/255.f; c[2]=p[3]/255.f; if (format==8) c[3]=p[0]/255.f; break;
    case 9: c[0]=c[1]=0; c[2]=p[0]/255.f; break;
    case 10: c[0]=0; c[1]=p[0]/255.f; c[2]=p[1]/255.f; break;
    case 11: c[3]=rsx_unhalf((uint16_t)be16(p)); c[2]=rsx_unhalf((uint16_t)be16(p+2)); c[1]=rsx_unhalf((uint16_t)be16(p+4)); c[0]=rsx_unhalf((uint16_t)be16(p+6)); break;
    case 12: c[3]=rsx_f(be32(p)); c[2]=rsx_f(be32(p+4)); c[1]=rsx_f(be32(p+8)); c[0]=rsx_f(be32(p+12)); break;
    case 13: c[0]=rsx_f(be32(p)); c[1]=c[2]=0; break;
    case 14: case 15: case 16: c[2]=p[1]/255.f; c[1]=p[2]/255.f; c[0]=p[3]/255.f; if (format==16) c[3]=p[0]/255.f; break;
    }
}
RsxStatus rsx_surface(Rsx *s,RsxSurface *t) {
    static const uint16_t pitch[]={0x20c,0x21c,0x280,0x284},offset[]={0x210,0x218,0x288,0x28c},dma[]={0x194,0x18c,0x1b4,0x1b8};
    uint32_t f=R(0x208);
    memset(t,0,sizeof *t);
    t->format=f&31; t->bytes=color_bytes(t->format);
    t->depth_format=f>>5&7; t->depth_bytes=t->depth_format==1?2:4;
    t->swizzled=(f>>8&15)==2;
    t->width=(R(0x200)&65535)+(R(0x200)>>16); t->height=(R(0x204)&65535)+(R(0x204)>>16);
    if (!t->bytes) return rsx_unsupported(s,"surface color format",(uint32_t[]){f,0,0,0});
    if (f>>12&15) return rsx_unsupported(s,"multisampled surface",(uint32_t[]){f,0,0,0});
    if (!t->width || !t->height || t->width>4096 || t->height>4096) return RSX_FAULT;
    unsigned target=R(0x220),mask=target==1?1:target==2?2:target==0x13?3:target==0x17?7:target==0x1f?15:0;
    t->targets=mask;
    for (unsigned i=0;i<4;i++) if (mask>>i&1) {
        t->color[i].pitch=t->swizzled?t->width*t->bytes:R(pitch[i])&0xffff; // MRT pitches share the layout of A
        if (!i && !t->swizzled) t->color[i].pitch=R(pitch[i])&0xffff;
        t->color[i].offset=R(offset[i]);
        t->color[i].location=R(dma[i])==0xfeed0001u;
        if (t->color[i].pitch<t->width*t->bytes) return RSX_FAULT;
        size_t n=t->swizzled?(size_t)t->width*t->height*t->bytes:(size_t)t->color[i].pitch*(t->height-1)+t->width*t->bytes;
        if (!rsx_at(s,t->color[i].location,t->color[i].offset,n)) return RSX_FAULT;
    }
    t->depth_pitch=t->swizzled?t->width*t->depth_bytes:R(0x22c);
    t->depth_offset=R(0x214);
    t->depth_location=R(0x198)==0xfeed0001u;
    return RSX_OK;
}
static uint8_t *depth_plane(Rsx *s,const RsxSurface *t) {
    if ((t->depth_offset|t->depth_pitch)&3 || t->depth_pitch<t->width*t->depth_bytes) return NULL;
    return rsx_at(s,t->depth_location,t->depth_offset,(size_t)t->depth_pitch*(t->height-1)+t->width*t->depth_bytes);
}
void rsx_scissor(const Rsx *s,const RsxSurface *t,unsigned b[4]) {
    unsigned x=R(0x8c0)&65535,y=R(0x8c4)&65535;
    b[0]=x; b[1]=y; b[2]=x+(R(0x8c0)>>16); b[3]=y+(R(0x8c4)>>16);
    if (b[2]>t->width) b[2]=t->width;
    if (b[3]>t->height) b[3]=t->height;
}
void rsx_viewport(const Rsx *s,float scale[4],float offset[4]) {
    if (!s->touched[0xa30>>2]) { // no viewport set: cover the surface, top left origin
        float w=(float)((R(0x200)&65535)+(R(0x200)>>16)),h=(float)((R(0x204)&65535)+(R(0x204)>>16));
        scale[0]=w/2; scale[1]=-h/2; scale[2]=1; scale[3]=0;
        offset[0]=w/2; offset[1]=h/2; offset[2]=0; offset[3]=0;
        return;
    }
    for (unsigned i=0;i<4;i++) { scale[i]=rsx_f(R(0xa30+4*i)); offset[i]=rsx_f(R(0xa20+4*i)); }
}
static uint8_t *pixel(uint8_t *base,const RsxSurface *t,unsigned pitch,unsigned bytes,unsigned x,unsigned y) {
    return t->swizzled?base+(size_t)rsx_morton(x,y,t->width,t->height)*bytes:base+(size_t)y*pitch+x*bytes;
}
static void note(Rsx *s,const RsxSurface *t,unsigned top,unsigned bottom,int depth) { // guest visible stores into main memory
    if (bottom<=top) return;
    for (unsigned i=0;i<4;i++) if (t->targets>>i&1 && t->color[i].location) rsx_stored(s,RSX_MAIN,t->color[i].offset+top*t->color[i].pitch,(size_t)(bottom-top)*t->color[i].pitch);
    if (depth && t->depth_location) rsx_stored(s,RSX_MAIN,t->depth_offset+top*t->depth_pitch,(size_t)(bottom-top)*t->depth_pitch);
}
static RsxStatus work(Rsx *s,uint64_t n) { s->work+=n; return s->work_limit && s->work>s->work_limit?RSX_LIMIT:RSX_OK; }

static RsxStatus clear(Rsx *s,uint32_t mask) {
    RsxSurface t;
    unsigned b[4];
    RsxStatus rc=rsx_surface(s,&t);
    if (rc) return rc;
    rsx_scissor(s,&t,b);
    if (b[0]>=b[2] || b[1]>=b[3]) return RSX_OK;
    if ((rc=work(s,(uint64_t)(b[2]-b[0])*(b[3]-b[1])))) return rc;
    uint32_t v=R(0x1d90),zs=R(0x1d8c);
    if (mask&0xf0) {
        float c[4]={(float)(v>>16&255)/255,(float)(v>>8&255)/255,(float)(v&255)/255,(float)(v>>24)/255};
        if (t.format==9) c[2]=(float)(v&255)/255;
        uint8_t packed[16];
        rsx_pack_color(t.format,c,packed);
        for (unsigned i=0;i<4;i++) if (t.targets>>i&1) {
            uint8_t *base=rsx_at(s,t.color[i].location,t.color[i].offset,1);
            for (unsigned y=b[1];y<b[3];y++) for (unsigned x=b[0];x<b[2];x++) {
                uint8_t *p=pixel(base,&t,t.color[i].pitch,t.bytes,x,y);
                if ((mask&0xf0)==0xf0 || (t.format!=8 && t.format!=16)) memcpy(p,packed,t.bytes);
                else { // partial channel clears of 8 bit surfaces
                    int swap=t.format==16;
                    if (mask&0x80) p[0]=packed[0];
                    if (mask&0x10) p[swap?3:1]=packed[swap?3:1];
                    if (mask&0x20) p[2]=packed[2];
                    if (mask&0x40) p[swap?1:3]=packed[swap?1:3];
                }
            }
        }
    }
    if (mask&3) {
        uint8_t *base=depth_plane(s,&t);
        if (!base) return RSX_FAULT;
        for (unsigned y=b[1];y<b[3];y++) for (unsigned x=b[0];x<b[2];x++) {
            uint8_t *p=pixel(base,&t,t.depth_pitch,t.depth_bytes,x,y);
            if (t.depth_bytes==2) { if (mask&1) put16(p,zs&65535); }
            else put32(p,(be32(p)&~((mask&1?0xffffff00u:0)|(mask&2?255u:0)))|(zs&((mask&1?0xffffff00u:0)|(mask&2?255u:0))));
        }
    }
    note(s,&t,b[1],b[3],mask&3);
    return RSX_OK;
}

typedef struct {
    Rsx *s;
    RsxSurface surface;
    unsigned box[4];
    float scale[4],offset[4];
    uint8_t *color[4],*depth;
    RsxTexture texture[16],vertex_texture[4];
    unsigned interpolants; // TEX coordinates in use
    uint32_t inputs;
    unsigned rows[2],covered;
    unsigned full[4];      // scissor before the split into bands
    int first;             // the band that counts primitives
    RsxCounters count;
} Draw;
static int compare(unsigned fn,double a,double b) {
    switch (fn&7) { case 0: return 0; case 1: return a<b; case 2: return a==b; case 3: return a<=b; case 4: return a>b; case 5: return a!=b; case 6: return a>=b; default: return 1; }
}
static inline int passes(unsigned fn,uint32_t a,uint32_t b) { unsigned bit=a<b?1:a==b?2:4; return (fn&bit)!=0; } // same encoding: less 1, equal 2, greater 4
static void sample_vertex(void *user,unsigned unit,const RsxVec *c,float lod,RsxVec *out) { rsx_sample(((Draw*)user)->vertex_texture+unit,c->v,lod,out->v); }
static void sample_fragment(void *user,unsigned unit,const RsxVec c[4],unsigned mode,const float extra[4],const RsxVec *dx,const RsxVec *dy,RsxVec out[4]) {
    Draw *d=user;
    const RsxTexture *t=d->texture+unit;
    unsigned n=t->cube || t->dimension==3?3:2;
    float size[3]={(float)t->width,(float)t->height,(float)t->depth};
    if (t->cube) size[1]=size[2]=size[0]/2,size[0]/=2;
    d->count.texels+=(unsigned)__builtin_popcount(d->covered);
    for (unsigned l=0;l<4;l++) {
        float lod=0;
        if (mode==2) lod=extra[l];
        else if (t->levels>1 || t->min!=t->mag) {
            float x=0,y=0;
            for (unsigned i=0;i<n;i++) {
                float a=mode==3?dx[l].v[i]:c[l|1].v[i]-c[l&2].v[i],b=mode==3?dy[l].v[i]:c[l|2].v[i]-c[l&1].v[i],k=t->normalized || t->cube?size[i]:1;
                x+=a*a*k*k; y+=b*b*k*k;
            }
            float m=x>y?x:y;
            lod=m>0?log2f(m)/2:-16;
            if (mode==1) lod+=extra[l];
        }
        rsx_sample(t,c[l].v,lod,out[l].v);
    }
}
static inline uint32_t depth_unpack(const RsxSurface *t,const uint8_t *p) { return t->depth_bytes==2?be16(p):be32(p)>>8; }
static uint32_t stencil_op(unsigned op,uint32_t v,uint32_t ref) {
    switch (op) {
    case 0: return 0;
    case 0x1e01: return ref&255;
    case 0x1e02: return v<255?v+1:255;
    case 0x1e03: return v?v-1:0;
    case 0x8507: return (v+1)&255;
    case 0x8508: return (v-1)&255;
    case 0x150a: return ~v&255;
    default: return v;
    }
}
static void factor(unsigned f,const float src[4],const float dst[4],const float k[4],float out[4]) {
    for (unsigned i=0;i<4;i++) switch (f) {
    case 0: out[i]=0; break;
    case 1: out[i]=1; break;
    case 0x300: out[i]=src[i]; break;
    case 0x301: out[i]=1-src[i]; break;
    case 0x302: out[i]=src[3]; break;
    case 0x303: out[i]=1-src[3]; break;
    case 0x304: out[i]=dst[3]; break;
    case 0x305: out[i]=1-dst[3]; break;
    case 0x306: out[i]=dst[i]; break;
    case 0x307: out[i]=1-dst[i]; break;
    case 0x308: out[i]=i==3?1:src[3]<1-dst[3]?src[3]:1-dst[3]; break;
    case 0x8001: out[i]=k[i]; break;
    case 0x8002: out[i]=1-k[i]; break;
    case 0x8003: out[i]=k[3]; break;
    case 0x8004: out[i]=1-k[3]; break;
    default: out[i]=0;
    }
}
static float equation(unsigned e,float a,float b,float s,float d) {
    switch (e) {
    case 0x8007: return s<d?s:d;
    case 0x8008: return s>d?s:d;
    case 0x800a: return a-b;
    case 0x800b: case 0xf005: return b-a;
    default: return a+b;
    }
}
static int blend_supported(Rsx *s) {
    unsigned v[]={R(0x314)&65535,R(0x314)>>16,R(0x318)&65535,R(0x318)>>16};
    for (unsigned i=0;i<4;i++) if (!(v[i]<2 || (v[i]>=0x300 && v[i]<=0x308) || (v[i]>=0x8001 && v[i]<=0x8004))) return 0;
    for (unsigned i=0;i<2;i++) { unsigned e=R(0x320)>>(16*i)&65535; if (e!=0x8006 && e!=0x8007 && e!=0x8008 && e!=0x800a && e!=0x800b) return 0; }
    return 1;
}
typedef float V4 __attribute__((vector_size(16)));
typedef int32_t I4 __attribute__((vector_size(16)));
typedef double D4 __attribute__((vector_size(32)));
// Opaque writes of all channels to 8 bit linear surfaces, as store_color would do.
static inline void store_opaque(uint8_t *p,unsigned format,const float in[4]) {
    V4 v; memcpy(&v,in,16);
    const V4 one={1,1,1,1};
    I4 low=v>=0,top=v<=one;
    v=(V4)(low&((top&(I4)v)|(~top&(I4)one)));
    I4 q=__builtin_convertvector(v*255+.5f,I4);
    p[0]=(uint8_t)(format==8?q[3]:format==5?255:0); p[1]=(uint8_t)q[0]; p[2]=(uint8_t)q[1]; p[3]=(uint8_t)q[2];
}
static void store_color(Draw *d,unsigned target,unsigned x,unsigned y,const float in[4]) {
    Rsx *s=d->s;
    const RsxSurface *t=&d->surface;
    uint8_t *p=pixel(d->color[target],t,t->color[target].pitch,t->bytes,x,y);
    unsigned mask; // blue green red alpha bits to rgba order
    if (!target) { uint32_t m=R(0x324); mask=(m>>16&1)|(m>>8&1)<<1|(m&1)<<2|(m>>24&1)<<3; }
    else { unsigned m=R(0x370)>>(4*target)&15; mask=(m>>1&1)|(m>>2&1)<<1|(m>>3&1)<<2|(m&1)<<3; }
    int blend=target?R(0x36c)>>target&1:R(0x310)&1;
    float c[4];
    int normalized=t->format!=11 && t->format!=12 && t->format!=13;
    for (unsigned i=0;i<4;i++) c[i]=normalized?clamp01(in[i]):in[i];
    if (R(0x374)&1 && normalized) { // glLogicOp on the stored bits, which replaces blending
        uint8_t in_bits[16],old_bits[16];
        blend=0;
        rsx_pack_color(t->format,c,in_bits); memcpy(old_bits,p,t->bytes);
        for (unsigned i=0;i<t->bytes;i++) {
            unsigned a=in_bits[i],b=old_bits[i],op=R(0x378)&15,v=0;
            if (op&1) v|=a&b;
            if (op&2) v|=a&~b;
            if (op&4) v|=~a&b;
            if (op&8) v|=~a&~b;
            in_bits[i]=(uint8_t)v;
        }
        if (mask==15) { memcpy(p,in_bits,t->bytes); if (t->format==5) p[0]=255; if (t->format==4) p[0]=0; return; }
        rsx_unpack_color(t->format,in_bits,c);
    }
    if (blend || mask!=15) {
        float old[4];
        rsx_unpack_color(t->format,p,old);
        if (blend) {
            uint32_t k=R(0x31c);
            float constant[4]={(float)(k>>16&255)/255,(float)(k>>8&255)/255,(float)(k&255)/255,(float)(k>>24)/255},a[4],b[4],aa[4],ba[4],r[4];
            factor(R(0x314)&65535,c,old,constant,a); factor(R(0x318)&65535,c,old,constant,b);
            factor(R(0x314)>>16,c,old,constant,aa); factor(R(0x318)>>16,c,old,constant,ba);
            for (unsigned i=0;i<3;i++) r[i]=equation(R(0x320)&65535,c[i]*a[i],old[i]*b[i],c[i],old[i]);
            r[3]=equation(R(0x320)>>16,c[3]*aa[3],old[3]*ba[3],c[3],old[3]);
            memcpy(c,r,sizeof c);
        }
        for (unsigned i=0;i<4;i++) if (!(mask>>i&1)) c[i]=old[i];
    }
    rsx_pack_color(t->format,c,p);
}
static double edge(const float *a,const float *b,double x,double y) { return ((double)b[0]-a[0])*(y-a[1])-((double)b[1]-a[1])*(x-a[0]); }
// Window space positions hold x, y, z and 1/w.
static RsxStatus triangle(Draw *d,const RsxVertex *v0,const RsxVertex *v1,const RsxVertex *v2,int front) {
    Rsx *s=d->s;
    const RsxVertex *v[3]={v0,v1,v2};
    double area=edge(v0->position,v1->position,v2->position[0],v2->position[1]);
    if (area==0 || area!=area) return RSX_OK;
    if (area<0) { const RsxVertex *t=v[1]; v[1]=v[2]; v[2]=t; area=-area; }
    float lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};
    for (unsigned i=0;i<3;i++) for (unsigned k=0;k<2;k++) { float p=v[i]->position[k]; if (p<lo[k]) lo[k]=p; if (p>hi[k]) hi[k]=p; }
    int left=(int)floorf(fmaxf(lo[0],0)),top=(int)floorf(fmaxf(lo[1],0)),right=(int)ceilf(fminf(hi[0],8192))+1,bottom=(int)ceilf(fminf(hi[1],8192))+1;
    if (left<(int)d->box[0]) left=(int)d->box[0];
    if (top<(int)d->box[1]) top=(int)d->box[1];
    if (right>(int)d->box[2]) right=(int)d->box[2];
    if (bottom>(int)d->box[3]) bottom=(int)d->box[3];
    if (left>=right) return RSX_OK;
    if (d->first) { // counts and limits do not depend on the number of bands
        int t=top,b=(int)ceilf(fminf(hi[1],8192))+1,e=(int)floorf(fmaxf(lo[1],0));
        t=e<(int)d->full[1]?(int)d->full[1]:e;
        if (b>(int)d->full[3]) b=(int)d->full[3];
        if (t<b) {
            RsxStatus rc=work(s,(uint64_t)(right-left)*(unsigned)(b-t));
            if (rc) return rc;
            ++d->count.triangles;
        }
    }
    if (top>=bottom) return RSX_OK;
    // Pixels on an edge belong to the triangle on its top or left side.
    int inclusive[3];
    double step[3][2];
    for (unsigned i=0;i<3;i++) {
        const float *a=v[(i+1)%3]->position,*b=v[(i+2)%3]->position;
        double dx=(double)b[0]-a[0],dy=(double)b[1]-a[1];
        step[i][0]=-dy; step[i][1]=dx;
        inclusive[i]=dy<0 || (dy==0 && dx>0);
    }
    unsigned fn=R(0xa6c),zenable=R(0xa74)&1,zwrite=R(0xa70)&1 && zenable;
    int two_sided=R(0x348)&1,stencil=R(0x328)&1 && d->surface.depth_bytes==4;
    unsigned sbase=two_sided && !front?0x34c:0x32c;
    double zmax=d->surface.depth_bytes==2?65535:16777215;
    // Depth slope and polygon offset
    double dzdx=0,dzdy=0,bias=0;
    for (unsigned i=0;i<3;i++) { dzdx+=step[i][0]*v[i]->position[2]/area; dzdy+=step[i][1]*v[i]->position[2]/area; }
    if (R(0xa68)&1) bias=fmax(fabs(dzdx),fabs(dzdy))*rsx_f(R(0xa78))+rsx_f(R(0xa7c))/zmax;
    const RsxProgram *program=s->fragment;
    uint32_t control=R(0x1d60);
    int wide=!s->touched[0x1d60>>2] || control&0x40,depth_export=(control&0xe)!=0;
    int flat=R(0x368)==0x1d00,two_side_light=R(0x142c)&1;
    if ((unsigned)top<d->rows[0]) d->rows[0]=(unsigned)top;
    if ((unsigned)bottom>d->rows[1]) d->rows[1]=(unsigned)bottom;
    const RsxSurface *t=&d->surface;
    int opaque=t->targets==1 && !t->swizzled && (t->format==8 || t->format==5) && !((R(0x310)|R(0x374))&1) && (R(0x324)&0x01010101)==0x01010101;
    size_t registers=program->registers*sizeof(uint32_t[4]);
    // Interpolants as doubles, vertex by vertex
    D4 color[3][2],tex[3][10];
    for (unsigned i=0;i<3;i++) {
        for (unsigned k=0;k<2;k++) if (d->inputs>>(1+k)&1) { V4 c; memcpy(&c,v[i]->color[k+(two_side_light && !front?2:0)],16); color[i][k]=__builtin_convertvector(c,D4); }
        for (unsigned k=0;k<10;k++) if (d->inputs>>(4+k)&1) { V4 c; memcpy(&c,v[i]->tex[k],16); tex[i][k]=__builtin_convertvector(c,D4); }
    }
    RsxFragmentEnv e; e.user=d; e.sample=sample_fragment; // inputs the program does not read stay unset
    RsxRegisters lane[4];
    for (int y=top&~1;y<bottom;y+=2) {
        // Pixels outside of these columns fail an edge test in both rows. One pixel of margin covers the rounding.
        double from=left,to=right;
        for (unsigned i=0;i<3;i++) {
            const float *a=v[(i+1)%3]->position; double dx=step[i][1],dy=-step[i][0],r0=dx*(y+.5-a[1]),r1=dx*(y+1.5-a[1]);
            if (dy>0) { double m=a[0]+(r0>r1?r0:r1)/dy+1; if (m<to) to=m; }
            else if (dy<0) { double m=a[0]+(r0>r1?r0:r1)/dy-2; if (m>from) from=m; }
            else if (r0<0 && r1<0) to=from;
        }
        if (!(from<to)) continue;
        int first=(int)from&~1,end=(int)ceil(to);
        if (end>right) end=right;
      for (int x=first;x<end;x+=2) {
        // Edge functions of the four lanes at once
        union { D4 v; double l[4]; int64_t i[4]; } w[3],z;
        typedef int64_t L4 __attribute__((vector_size(32)));
        const D4 px=(D4){x,x+1,x,x+1}+.5,py=(D4){y,y,y+1,y+1}+.5,none={0},all={1,1,1,1};
        L4 in={-1,-1,-1,-1};
        for (unsigned i=0;i<3;i++) {
            const float *a=v[(i+1)%3]->position;
            w[i].v=step[i][1]*(py-(double)a[1])-(-step[i][0])*(px-(double)a[0]);
            in&=inclusive[i]?w[i].v>=none:w[i].v>none;
        }
        unsigned covered=(unsigned)((in[0]&1)|(in[1]&2)|(in[2]&4)|(in[3]&8));
        if (!covered) continue;
        if (x<left) covered&=10;
        if (x+1>=right) covered&=5;
        if (y<top) covered&=12;
        if (y+1>=bottom) covered&=3;
        z.v=(w[0].v*(double)v[0]->position[2]+w[1].v*(double)v[1]->position[2]+w[2].v*(double)v[2]->position[2])/area+bias;
        L4 low=z.v<=none,top1=z.v>=all;
        z.v=(D4)(~low&((top1&(L4)all)|(~top1&(L4)z.v)));
        if (!covered) continue;
        // Early depth test when the program cannot change the outcome.
        if (zenable && !stencil && !depth_export && !program->kills && !(R(0x304)&1)) {
            for (unsigned l=0;l<4;l++) if (covered>>l&1) {
                uint8_t *p=pixel(d->depth,&d->surface,d->surface.depth_pitch,d->surface.depth_bytes,(unsigned)(x+(int)(l&1)),(unsigned)(y+(int)(l>>1)));
                if (!passes(fn,(uint32_t)(z.l[l]*zmax+.5),depth_unpack(&d->surface,p))) covered&=~(1u<<l);
            }
            if (!covered) continue;
        }
        e.covered=d->covered=covered;
        for (unsigned l=0;l<4;l++) {
            double a[3],sum=0;
            for (unsigned i=0;i<3;i++) { a[i]=w[i].l[l]*v[i]->position[3]; sum+=a[i]; }
            if (sum==0) sum=1e-30;
            for (unsigned i=0;i<3;i++) a[i]/=sum;
            e.inverse_w[l]=(float)(sum/area);
            RsxVec *in;
#define MIX(field) (float)(a[0]*v[0]->field+a[1]*v[1]->field+a[2]*v[2]->field)
            uint32_t need=d->inputs;
            if (need&1) {
                in=&e.input[0][l];
                in->v[0]=(float)(x+(int)(l&1))+.5f; in->v[1]=(float)(y+(int)(l>>1))+.5f; in->v[2]=(float)z.l[l]; in->v[3]=e.inverse_w[l];
                if (s->touched[0x1d88>>2] && !(R(0x1d88)>>12&1)) in->v[1]=(float)(R(0x1d88)&0xfff)-in->v[1];
            }
            for (unsigned k=0;k<2;k++) if (need>>(1+k)&1) {
                if (flat) { memcpy(e.input[1+k][l].v,v2->color[k+(two_side_light && !front?2:0)],16); continue; }
                V4 c=__builtin_convertvector(a[0]*color[0][k]+a[1]*color[1][k]+a[2]*color[2][k],V4); memcpy(e.input[1+k][l].v,&c,16);
            }
            if (need&8) {
                float f=MIX(fog),q=1,p0=rsx_f(R(0x8d0)),p1=rsx_f(R(0x8d4));
                switch (R(0x8cc)) {
                case 0x2601: q=p1*f+(p0-1); break;
                case 0x804: q=p1*fabsf(f)+(p0-1); break;
                case 0x800: q=exp2f((p1*f+(p0-1.5f))*16); break;
                case 0x802: q=exp2f((p1*fabsf(f)+(p0-1.5f))*16); break;
                case 0x801: q=p1*f+(p0-1.5f); q=exp2f(-(q*q)*32); break;
                case 0x803: q=p1*fabsf(f)+(p0-1.5f); q=exp2f(-(q*q)*32); break;
                default: q=0;
                }
                e.input[3][l]=(RsxVec){{f,clamp01(q),0,0}};
            }
            for (unsigned k=0;k<10;k++) if (need>>(4+k)&1) {
                V4 c=__builtin_convertvector(a[0]*tex[0][k]+a[1]*tex[1][k]+a[2]*tex[2][k],V4); memcpy(e.input[4+k][l].v,&c,16);
                if (R(0xb40+4*k)&1) { e.input[4+k][l].v[2]=0; e.input[4+k][l].v[3]=e.inverse_w[l]; }
            }
            if (need>>14&1) for (unsigned i=0;i<4;i++) e.input[14][l].v[i]=front?1:-1;
#undef MIX
        }
        for (unsigned l=0;l<4;l++) memset(lane+l,0,registers);
        unsigned alive=rsx_run_fragment(program,&e,lane)&covered;
        for (unsigned l=0;l<4;l++) if (alive>>l&1) {
            unsigned px=(unsigned)(x+(int)(l&1)),py=(unsigned)(y+(int)(l>>1));
            float out[4];
            rsx_read_register(lane+l,0,!wide,out);
            if (R(0x304)&1) {
                double ref=(R(0x30c)&255)/255.0; // compared at 8 bits
                if (!compare(R(0x308),floor(clamp01(out[3])*255+.5)/255,ref)) continue;
            }
            double depth=z.l[l];
            if (depth_export) { float r1[4]; rsx_read_register(lane+l,1,0,r1); depth=clamp01(r1[2]); }
            if (d->depth) {
                uint8_t *p=pixel(d->depth,&d->surface,d->surface.depth_pitch,d->surface.depth_bytes,px,py);
                uint32_t value=(uint32_t)(depth*zmax+.5);
                int pass=!zenable || passes(fn,value,depth_unpack(&d->surface,p));
                if (stencil) {
                    uint32_t old=p[3],mask=R(sbase),ref=R(sbase+8)&255,fmask=R(sbase+12)&255;
                    int ok=compare(R(sbase+4),ref&fmask,old&fmask);
                    uint32_t next=stencil_op(R(sbase+(ok?pass?24:20:16)),old,ref);
                    p[3]=(uint8_t)((old&~mask)|(next&mask));
                    pass=pass && ok;
                }
                if (!pass) continue;
                if (zwrite) { if (d->surface.depth_bytes==2) put16(p,value); else { p[0]=(uint8_t)(value>>16); p[1]=(uint8_t)(value>>8); p[2]=(uint8_t)value; } }
            }
            if (R(0x17cc)&1) ++d->count.zpass;
            ++d->count.fragments;
            if (opaque) { store_opaque(d->color[0]+(size_t)py*t->color[0].pitch+px*4,t->format,out); continue; }
            for (unsigned k=0;k<4;k++) if (d->surface.targets>>k&1) {
                // Targets read R0, R2, R3, R4 or H0, H4, H6, H8. Surface B alone receives output zero.
                unsigned output=d->surface.targets==2?0:k;
                static const uint8_t full[]={0,2,3,4},half[]={0,4,6,8};
                if (output) rsx_read_register(lane+l,wide?full[output]:half[output],!wide,out); else rsx_read_register(lane+l,0,!wide,out);
                store_color(d,k,px,py,out);
            }
        }
      }
    }
    return RSX_OK;
}

static float plane(const Draw *d,const RsxVertex *v,unsigned i) {
    const float *p=v->position;
    float z=p[2]*d->scale[2]+p[3]*d->offset[2];
    switch (i) { case 0: return p[3]-1e-6f; case 1: return p[3]+p[0]; case 2: return p[3]-p[0]; case 3: return p[3]+p[1]; case 4: return p[3]-p[1]; case 5: return z; default: return p[3]-z; }
}
static void blend_vertex(RsxVertex *o,const RsxVertex *a,const RsxVertex *b,float t) {
    const float *x=(const float*)a,*y=(const float*)b;
    float *r=(float*)o;
    for (unsigned i=0;i<sizeof *o/4;i++) r[i]=x[i]+(y[i]-x[i])*t;
}
static void project(const Draw *d,RsxVertex *v) {
    float w=1/v->position[3];
    for (unsigned i=0;i<3;i++) v->position[i]=v->position[i]*w*d->scale[i]+d->offset[i];
    v->position[3]=w;
}
static RsxStatus emit(Draw *d,const RsxVertex *a,const RsxVertex *b,const RsxVertex *c) {
    Rsx *s=d->s;
    RsxVertex poly[2][12];
    unsigned n=3;
    int changed=0;
    poly[0][0]=*a; poly[0][1]=*b; poly[0][2]=*c;
    const RsxVertex *last=c; // provoking vertex keeps flat colors
    unsigned planes=R(0x1d78)&1 || !s->touched[0x1d78>>2]?7:5; // depth clamp instead of clipping
    unsigned from=0;
    for (unsigned k=0;k<planes && n;k++) {
        const RsxVertex *src=poly[from]; RsxVertex *dst=poly[from^1];
        float dist[12];
        int out=0;
        for (unsigned i=0;i<n;i++) { dist[i]=plane(d,src+i,k); out|=!(dist[i]>=0); }
        if (!out) continue;
        unsigned used=0;
        for (unsigned i=0;i<n;i++) {
            unsigned j=(i+n-1)%n;
            if ((dist[j]>=0)!=(dist[i]>=0) && used<12) blend_vertex(dst+used++,src+j,src+i,dist[j]/(dist[j]-dist[i]));
            if (dist[i]>=0 && used<12) dst[used++]=src[i];
        }
        changed=1; n=used; from^=1;
    }
    d->count.clipped+=(unsigned)changed;
    if (n<3) return RSX_OK;
    RsxVertex *p=poly[from];
    for (unsigned i=0;i<n;i++) project(d,p+i);
    double area=0;
    for (unsigned i=1;i+1<n;i++) area+=edge(p[0].position,p[i].position,p[i+1].position[0],p[i+1].position[1]);
    int ccw=area<0,front=R(0x1834)==0x900?!ccw:ccw; // window y grows downwards
    if (R(0x183c)&1) {
        unsigned cull=R(0x1830);
        if (cull==0x408 || (cull==0x404 && front) || (cull==0x405 && !front)) { ++d->count.culled; return RSX_OK; }
    }
    if (R(0x368)==0x1d00) for (unsigned i=0;i<n;i++) memcpy(p[i].color,last->color,sizeof last->color);
    for (unsigned i=1;i+1<n;i++) { RsxStatus rc=triangle(d,p,p+i,p+i+1,front); if (rc) return rc; }
    return RSX_OK;
}
// Points and lines become screen aligned quads.
static RsxStatus wide(Draw *d,const RsxVertex *a,const RsxVertex *b,float size,int point) {
    Rsx *s=d->s;
    float cw=a->position[3];
    if (!(cw>1e-6f) || !(b->position[3]>1e-6f)) return RSX_OK;
    RsxVertex q[4]={*a,*a,*b,*b};
    for (unsigned i=0;i<4;i++) project(d,q+i);
    if (point) {
        for (unsigned i=0;i<4;i++) {
            q[i].position[0]+=(i&1?.5f:-.5f)*size; q[i].position[1]+=(i&2?.5f:-.5f)*size;
            uint32_t sprite=R(0x1ee8);
            if (sprite&1) for (unsigned k=0;k<10;k++) if (sprite>>(8+k)&1) { q[i].tex[k][0]=(float)(i&1); q[i].tex[k][1]=(float)(i>>1); q[i].tex[k][2]=0; q[i].tex[k][3]=1; }
        }
    } else {
        float x=q[2].position[0]-q[0].position[0],y=q[2].position[1]-q[0].position[1];
        int steep=fabsf(y)>fabsf(x);
        for (unsigned i=0;i<4;i++) q[i].position[steep?0:1]+=(i&1?.5f:-.5f)*size;
    }
    RsxStatus rc=triangle(d,q,q+1,q+2,1);
    return rc?rc:triangle(d,q+1,q+3,q+2,1);
}
enum { MOST_BANDS=2*(PLATFORM_WORKERS+1) };
typedef struct { Draw *part; const RsxDraw *in; const RsxVertex *vertex; RsxStatus rc[MOST_BANDS]; } Split;
static RsxStatus primitives(Draw *d,const RsxDraw *in,const RsxVertex *v) {
    Rsx *s=d->s;
    RsxStatus rc=RSX_OK;
    unsigned start=0,cut=0;
    float point=rsx_f(R(0x1ee0)),line=(float)(R(0x3b8)&511)/8.f;
    if (!(line>=1)) line=1;
    while (start<in->count && !rc) {
        while (cut<in->restarts && in->restart[cut]<=start) ++cut;
        unsigned end=cut<in->restarts?in->restart[cut]:in->count;
        const RsxVertex *p=v+start;
        unsigned n=end-start;
        switch (in->primitive) {
        case 1: for (unsigned i=0;i<n && !rc;i++) rc=wide(d,p+i,p+i,s->vertex->outputs>>6&1 && p[i].point>0?p[i].point:point,1); break;
        case 2: for (unsigned i=0;i+1<n && !rc;i+=2) rc=wide(d,p+i,p+i+1,line,0); break;
        case 3: case 4: for (unsigned i=0;i+1<n && !rc;i++) rc=wide(d,p+i,p+i+1,line,0); if (in->primitive==3 && n>2 && !rc) rc=wide(d,p+n-1,p,line,0); break;
        case 5: for (unsigned i=0;i+2<n && !rc;i+=3) rc=emit(d,p+i,p+i+1,p+i+2); break;
        case 6: for (unsigned i=0;i+2<n && !rc;i++) rc=i&1?emit(d,p+i+1,p+i,p+i+2):emit(d,p+i,p+i+1,p+i+2); break;
        case 7: case 10: for (unsigned i=1;i+1<n && !rc;i++) rc=emit(d,p,p+i,p+i+1); break;
        case 8: for (unsigned i=0;i+3<n && !rc;i+=4) { rc=emit(d,p+i,p+i+1,p+i+2); if (!rc) rc=emit(d,p+i,p+i+2,p+i+3); } break;
        case 9: for (unsigned i=0;i+3<n && !rc;i+=2) { rc=emit(d,p+i,p+i+1,p+i+3); if (!rc) rc=emit(d,p+i,p+i+3,p+i+2); } break;
        }
        start=end;
        if (cut<in->restarts && in->restart[cut]==end) ++cut;
    }
    return rc;
}
static void band(void *arg,unsigned i) { Split *j=arg; if (j->part[i].box[1]<j->part[i].box[3]) j->rc[i]=primitives(j->part+i,j->in,j->vertex); }
typedef struct { Draw *d; const RsxDraw *in; RsxVertex *vertex; unsigned slices; int failed; } Shade;
static void shade_slice(void *arg,unsigned slice) {
    Shade *j=arg;
    Rsx *s=j->d->s;
    RsxVertexEnv env={.constant=s->constant,.booleans=R(0x1ff8),.user=j->d,.sample=sample_vertex};
    for (unsigned i=(unsigned)((uint64_t)j->in->count*slice/j->slices),end=(unsigned)((uint64_t)j->in->count*(slice+1)/j->slices);i<end;i++) {
        RsxVec out[16];
        RsxVertex *v=j->vertex+i;
        env.input=(const RsxVec*)j->in->attribute[i];
        if (!rsx_run_vertex(s->vertex,&env,out)) { __atomic_store_n(&j->failed,1,__ATOMIC_RELAXED); return; }
        memcpy(v->position,out[0].v,16);
        for (unsigned k=0;k<4;k++) memcpy(v->color[k],out[1+k].v,16);
        v->fog=out[5].v[0]; v->point=out[6].v[0];
        for (unsigned k=0;k<8;k++) memcpy(v->tex[k],out[7+k].v,16);
        memcpy(v->tex[8],out[15].v,16); memcpy(v->tex[9],out[6].v,16);
    }
}
// Window rectangle that holds every vertex, or the whole box when some lie behind the viewer.
static void bounds(const Draw *d,const RsxVertex *v,unsigned count,unsigned margin,unsigned b[4]) {
    float lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};
    memcpy(b,d->box,sizeof d->box);
    for (unsigned i=0;i<count;i++) {
        if (!(v[i].position[3]>1e-6f)) return;
        for (unsigned k=0;k<2;k++) { float p=v[i].position[k]/v[i].position[3]*d->scale[k]+d->offset[k]; if (p!=p) return; if (p<lo[k]) lo[k]=p; if (p>hi[k]) hi[k]=p; }
    }
    for (unsigned k=0;k<2;k++) {
        float from=lo[k]-(float)margin,to=hi[k]+(float)margin;
        if (from>(float)b[k]) b[k]=from<(float)b[k+2]?(unsigned)from:b[k+2];
        if (to<(float)b[k+2]) b[k+2]=to>(float)b[k]?(unsigned)to:b[k];
    }
}
static RsxStatus draw(Rsx *s,const RsxDraw *in) {
    static Draw state;
    Draw *d=&state;
    memset(d,0,offsetof(Draw,texture)); memset(&d->count,0,sizeof d->count);
    d->s=s;
    RsxStatus rc=rsx_surface(s,&d->surface);
    if (rc) return rc;
    if ((R(0x310)&1 || R(0x36c)&14) && !blend_supported(s)) return rsx_unsupported(s,"blend function",(uint32_t[]){R(0x314),R(0x318),R(0x320),0});
    if (R(0x1828)!=0x1b02 || R(0x182c)!=0x1b02) return rsx_unsupported(s,"polygon mode",(uint32_t[]){R(0x1828),R(0x182c),0,0});
    rsx_scissor(s,&d->surface,d->box);
    rsx_viewport(s,d->scale,d->offset);
    for (unsigned i=0;i<4;i++) if (d->surface.targets>>i&1) d->color[i]=rsx_at(s,d->surface.color[i].location,d->surface.color[i].offset,1);
    if ((R(0xa74)|R(0x328))&1) { d->depth=depth_plane(s,&d->surface); if (!d->depth) return RSX_FAULT; }
    for (unsigned i=0;i<16;i++) if (s->fragment->textures>>i&1 && (rc=rsx_texture(s,i,0,d->texture+i))) return rc;
    for (unsigned i=0;i<4;i++) if (s->vertex->textures>>i&1 && (rc=rsx_texture(s,i,1,d->vertex_texture+i))) return rc;
    d->inputs=s->fragment->inputs;
    d->rows[0]=~0u; d->rows[1]=0;
    RsxVertex *v=malloc((size_t)in->count*sizeof *v);
    if (!v) return RSX_LIMIT;
    Shade shade={d,in,v,0,0};
    shade.slices=in->count<256?1:platform_parallel_width();
    if (shade.slices>1) platform_parallel(shade_slice,&shade,shade.slices); else shade_slice(&shade,0);
    if (shade.failed) { free(v); return rsx_unsupported(s,"vertex program does not finish",NULL); }
    // Large draws are split into horizontal bands of whole quads, one per core.
    unsigned area[4]; memcpy(area,d->box,sizeof area);
    if (in->primitive>=5) bounds(d,v,in->count,2,area); // points and lines have a width
    unsigned rows=area[3]>area[1]?area[3]-area[1]:0,bands=(uint64_t)(area[2]>area[0]?area[2]-area[0]:0)*rows<24000?1:platform_parallel_width()*2;
    if (bands>MOST_BANDS) bands=MOST_BANDS;
    if (bands>rows/8) bands=rows/8;
    if (!bands) bands=1;
    static Draw part[MOST_BANDS];
    Split job={part,in,v,{0}};
    for (unsigned i=0;i<bands;i++) {
        part[i]=*d;
        memcpy(part[i].full,d->box,sizeof d->box);
        part[i].first=!i;
        if (i) part[i].box[1]=(area[1]+rows*i/bands)&~1u;
        if (i+1<bands) part[i].box[3]=(area[1]+rows*(i+1)/bands)&~1u;
    }
    platform_parallel(band,&job,bands);
    for (unsigned i=0;i<bands;i++) {
        const RsxCounters *c=&part[i].count;
        if (job.rc[i] && !rc) rc=job.rc[i];
        s->counters.texels+=c->texels; s->counters.fragments+=c->fragments; s->counters.triangles+=c->triangles; s->counters.zpass+=c->zpass; s->counters.clipped+=c->clipped; s->counters.culled+=c->culled;
        if (part[i].rows[0]<d->rows[0]) d->rows[0]=part[i].rows[0];
        if (part[i].rows[1]>d->rows[1]) d->rows[1]=part[i].rows[1];
    }
    free(v);
    note(s,&d->surface,d->rows[0],d->rows[1],1);
    return rc;
}
const RsxBackend rsx_software={"software",clear,draw,NULL,NULL,NULL,NULL};
