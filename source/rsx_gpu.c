// SPDX-License-Identifier: MIT
// RSX drawing through a GPU device: programs become SPIR-V, surfaces and textures
// live in device images that are kept coherent with guest memory.
#include "rsx.h"
#include "gpu.h"
#include "rsx_spirv.h"
#include "platform.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define R(m) (s->reg[(m)>>2])
enum { SURFACES=24, TEXTURES=256, PROGRAMS=512, HEAD=32 };
typedef struct {
    GpuImage *image;
    unsigned location,pitch,width,height,format,bytes,swizzled,depth,real_width,real_height;
    uint32_t offset;
    size_t size;
    int dirty,stale;       // GPU is newer, or guest memory is
    uint64_t used,hash,checked;   // guest memory after the last transfer
} Surface;
typedef struct { GpuImage *image; uint32_t reg[HEAD/4]; unsigned location,vertex; uint32_t offset; size_t size; uint64_t hash,checked,used; } Texture;
const char gpu_pending[]="shader still compiling";
char gpu_title[48];
typedef struct { GpuProgram *program; uint64_t hash; RsxShaderKey key; int fragment,bad; uint32_t *words; size_t word_count; } Program;
typedef struct {
    GpuDevice *device;
    unsigned scale;
    Surface surface[SURFACES];
    Texture texture[TEXTURES];
    Program program[PROGRAMS];
    unsigned programs;
    uint64_t clock,epoch;
    uint8_t *buffer; size_t capacity;
    uint32_t *indices; size_t index_capacity;
    uint8_t *frame; size_t frame_capacity;
    int busy;
    GpuStats stats;
    GpuUpscaler *upscaler;
} Gpu;
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static void *room(void *p,size_t *cap,size_t need) {
    if (need<=*cap) return p;
    void *n=realloc(p,need);
    if (n) *cap=need;
    return n;
}
static int buffer(Gpu *g,size_t n) { void *p=room(g->buffer,&g->capacity,n); if (!p) return 0; g->buffer=p; return 1; }
static uint64_t hash(const uint8_t *p,size_t n) {
    uint64_t h=n*UINT64_C(0x9e3779b97f4a7c15),v;
    for (;n>=8;n-=8,p+=8) { memcpy(&v,p,8); h=(h^v)*UINT64_C(0xff51afd7ed558ccd); h^=h>>32; }
    for (;n;n--) h=(h^*p++)*UINT64_C(0x100000001b3);
    return h^h>>29;
}
static uint8_t *texel_at(uint8_t *base,const Surface *f,unsigned x,unsigned y) {
    return f->swizzled?base+(size_t)rsx_morton(x,y,f->width,f->height)*f->bytes:base+(size_t)y*f->pitch+x*f->bytes;
}
static GpuFormat target_format(unsigned f) { return f==11?GPU_RGBA16F:f==12||f==13?GPU_RGBA32F:GPU_RGBA8; }
static unsigned texel_size(GpuFormat f) { return f==GPU_RGBA16F?8:f==GPU_RGBA32F?16:4; }
static int has_alpha(unsigned f) { return f==8 || f==11 || f==12 || f==16; }
static void encode(GpuFormat f,const float c[4],uint8_t *p) {
    if (f==GPU_RGBA8) for (unsigned i=0;i<4;i++) { float v=c[i]; p[i]=(uint8_t)((v>=0?v<=1?v:1:0)*255+.5f); }
    else if (f==GPU_RGBA16F) { uint16_t h[4]; for (unsigned i=0;i<4;i++) h[i]=rsx_half(c[i]); memcpy(p,h,8); }
    else memcpy(p,c,16);
}
static void decode(GpuFormat f,const uint8_t *p,float c[4]) {
    if (f==GPU_RGBA8) for (unsigned i=0;i<4;i++) c[i]=p[i]/255.f;
    else if (f==GPU_RGBA16F) { uint16_t h[4]; memcpy(h,p,8); for (unsigned i=0;i<4;i++) c[i]=rsx_unhalf(h[i]); }
    else memcpy(c,p,16);
}
static int overlap(const Surface *f,unsigned location,uint32_t offset,size_t size) {
    return f->image && f->location==location && (uint64_t)offset<(uint64_t)f->offset+f->size && (uint64_t)f->offset<(uint64_t)offset+size;
}
static int write_back(Rsx *s,Surface *f) { // device image to guest memory
    Gpu *g=s->gpu;
    if (!f->dirty) return 1;
    unsigned texel=f->depth?4:texel_size(target_format(f->format));
    size_t need=(size_t)f->real_width*f->real_height*texel;
    uint8_t *base=rsx_at(s,f->location,f->offset,f->size);
    if (!base || !buffer(g,need) || !g->device->download(g->device,f->image,g->buffer,need)) return 0;
    ++g->stats.downloads;
    int fast=!f->depth && !f->swizzled && (f->format==5 || f->format==8);
    for (unsigned y=0;y<f->height;y++) {
        unsigned sy=(unsigned)(((uint64_t)y*2+1)*f->real_height/(2*f->height));
        const uint8_t *row=g->buffer+(size_t)sy*f->real_width*texel;
        for (unsigned x=0;x<f->width;x++) {
            const uint8_t *p=row+(size_t)(f->real_width==f->width?x:((uint64_t)x*2+1)*f->real_width/(2*f->width))*texel;
            uint8_t *o=fast?base+(size_t)y*f->pitch+4*x:texel_at(base,f,x,y);
            if (fast) { o[0]=f->format==5?255:p[3]; o[1]=p[0]; o[2]=p[1]; o[3]=p[2]; continue; }
            if (f->depth) {
                uint32_t v; memcpy(&v,p,4);
                if (f->bytes==2) { unsigned d=(unsigned)(((uint64_t)(v&0xffffff)*65535+0x7fffff)/0xffffff); o[0]=(uint8_t)(d>>8); o[1]=(uint8_t)d; }
                else { o[0]=(uint8_t)(v>>16); o[1]=(uint8_t)(v>>8); o[2]=(uint8_t)v; o[3]=(uint8_t)(v>>24); }
                continue;
            }
            float c[4]; decode(target_format(f->format),p,c); rsx_pack_color(f->format,c,o);
        }
    }
    f->dirty=0;
    g->busy=1; rsx_stored(s,f->location,f->offset,f->size); g->busy=0;
    f->hash=hash(base,f->size); f->checked=g->epoch;
    return 1;
}
static int refresh(Rsx *s,Surface *f) { // guest memory to device image
    Gpu *g=s->gpu;
    unsigned texel=f->depth?4:texel_size(target_format(f->format));
    size_t need=(size_t)f->real_width*f->real_height*texel;
    uint8_t *base=rsx_at(s,f->location,f->offset,f->size);
    if (!base || !buffer(g,need)) return 0;
    for (unsigned y=0;y<f->real_height;y++) for (unsigned x=0;x<f->real_width;x++) {
        unsigned gx=(unsigned)((uint64_t)x*f->width/f->real_width),gy=(unsigned)((uint64_t)y*f->height/f->real_height);
        const uint8_t *p=texel_at(base,f,gx,gy);
        uint8_t *o=g->buffer+((size_t)y*f->real_width+x)*texel;
        if (f->depth) {
            uint32_t v=f->bytes==2?(uint32_t)(((uint64_t)((unsigned)p[0]<<8|p[1])*0xffffff+32767)/65535):be32(p)>>8|(uint32_t)p[3]<<24;
            memcpy(o,&v,4);
        } else { float c[4]; rsx_unpack_color(f->format,p,c); encode(target_format(f->format),c,o); }
    }
    ++g->stats.uploads; g->stats.upload_bytes+=need;
    f->stale=0; f->hash=hash(base,f->size); f->checked=g->epoch;
    return g->device->upload(g->device,f->image,0,0,g->buffer,need);
}
static int settle(Rsx *s,unsigned location,uint32_t offset,size_t size) { // guest memory up to date
    Gpu *g=s->gpu;
    for (unsigned i=0;i<SURFACES;i++) {
        Surface *f=g->surface+i;
        if (overlap(f,location,offset,size) && !write_back(s,f)) return 0;
    }
    return 1;
}
static void touch_textures(Gpu *g,unsigned location,uint32_t offset,size_t size) {
    for (unsigned i=0;i<TEXTURES;i++) {
        Texture *t=g->texture+i;
        if (t->image && t->location==location && (uint64_t)offset<(uint64_t)t->offset+t->size && (uint64_t)t->offset<(uint64_t)offset+size) t->checked=0;
    }
}
static Surface *surface(Rsx *s,const RsxSurface *t,int which,int overwrite) { // 0..3 color, 4 depth
    Gpu *g=s->gpu;
    Surface want={.width=t->width,.height=t->height,.swizzled=t->swizzled},*free=NULL,*old=NULL;
    if (which==4) { want.depth=1; want.location=t->depth_location; want.offset=t->depth_offset; want.pitch=t->depth_pitch; want.bytes=t->depth_bytes; want.format=t->depth_format; }
    else { want.location=t->color[which].location; want.offset=t->color[which].offset; want.pitch=t->color[which].pitch; want.bytes=t->bytes; want.format=t->format; }
    if (want.pitch<want.width*want.bytes) return NULL;
    want.size=want.swizzled?(size_t)want.width*want.height*want.bytes:(size_t)want.pitch*(want.height-1)+want.width*want.bytes;
    if (!rsx_at(s,want.location,want.offset,want.size)) return NULL;
    for (unsigned i=0;i<SURFACES;i++) {
        Surface *f=g->surface+i;
        if (!f->image) { if (!free) free=f; continue; }
        if (f->location==want.location && f->offset==want.offset && f->pitch==want.pitch && f->width==want.width && f->height==want.height && f->format==want.format && f->depth==want.depth && f->swizzled==want.swizzled) {
            // Something else may have drawn over the same memory.
            for (unsigned k=0;k<SURFACES;k++) if (g->surface+k!=f && overlap(g->surface+k,f->location,f->offset,f->size) && g->surface[k].dirty) {
                if (!write_back(s,g->surface+k)) return NULL;
                f->stale=1;
            }
            // The processor may have written the surface since the last synchronization.
            if (!overwrite && !f->stale && !f->dirty && f->checked!=g->epoch) { f->checked=g->epoch; f->stale=hash(rsx_at(s,f->location,f->offset,f->size),f->size)!=f->hash; }
            if (overwrite) f->stale=0;
            if (f->stale && !refresh(s,f)) return NULL;
            f->used=++g->clock; ++g->stats.surface_hits;
            return f;
        }
        if (!old || f->used<old->used) old=f;
    }
    if (!settle(s,want.location,want.offset,want.size)) return NULL;
    if (!free) { if (!write_back(s,old)) return NULL; g->device->image_free(g->device,old->image); free=old; }
    else ++g->stats.surfaces;
    unsigned scale=want.width<=64 && want.height<=64?100:g->scale; // lookup tables keep their size
    want.real_width=(want.width*scale+50)/100; want.real_height=(want.height*scale+50)/100;
    if (!want.real_width) want.real_width=1;
    if (!want.real_height) want.real_height=1;
    GpuImageInfo info={want.depth?GPU_D24S8:target_format(want.format),want.real_width,want.real_height,1,1,0,1};
    want.image=g->device->image(g->device,&info);
    want.used=++g->clock;
    *free=want;
    if (!want.image || (!overwrite && !refresh(s,free))) { if (free->image) g->device->image_free(g->device,free->image); memset(free,0,sizeof *free); return NULL; }
    return free;
}
static void drawn(Rsx *s,Surface *f) {
    Gpu *g=s->gpu;
    f->dirty=1;
    for (unsigned i=0;i<SURFACES;i++) if (g->surface+i!=f && overlap(g->surface+i,f->location,f->offset,f->size)) g->surface[i].stale=1;
    touch_textures(g,f->location,f->offset,f->size);
}

static int wrap_mode(unsigned m) { return m==2?GPU_WRAP_MIRROR:m==4?GPU_WRAP_BORDER:m<=1?GPU_WRAP_REPEAT:m>=6?GPU_WRAP_MIRROR_ONCE:GPU_WRAP_EDGE; }
static GpuImage *texture(Rsx *s,unsigned unit,int vertex,RsxTexture *t,GpuSampler *k,RsxStatus *rc) {
    Gpu *g=s->gpu;
    if ((*rc=rsx_texture(s,unit,vertex,t))) return NULL;
    memset(k,0,sizeof *k);
    for (unsigned i=0;i<3;i++) k->wrap[i]=(uint8_t)(t->cube?GPU_WRAP_EDGE:wrap_mode(t->wrap[i]));
    k->min_linear=t->min==2 || t->min==4 || t->min>=6; k->mag_linear=t->mag!=1;
    k->mip=t->levels==1 || t->min<=2?0:t->min<=4?1:2;
    k->bias=t->bias; k->min_lod=t->min_lod; k->max_lod=t->max_lod>0 || t->min_lod>0?t->max_lod:16;
    uint32_t b=t->border_color;
    k->border[0]=(float)(b>>16&255)/255; k->border[1]=(float)(b>>8&255)/255; k->border[2]=(float)(b&255)/255; k->border[3]=(float)(b>>24)/255;
    *rc=RSX_FAULT;
    // A color surface sampled exactly as it was drawn needs no copy.
    int plain=!t->remap || (t->remap&0xffff)==0xaae4;
    for (unsigned i=0;i<SURFACES && t->format==5 && plain && !t->srgb && t->levels==1 && !t->cube && t->dimension==2;i++) {
        Surface *f=g->surface+i;
        if (f->image && !f->stale && f->dirty && f->format==8 && f->location==t->location && f->offset==t->offset && f->width==t->width && f->height==t->height && f->swizzled==t->swizzled && (t->swizzled || f->pitch==t->pitch)) {
            f->used=++g->clock; *rc=RSX_OK; return f->image;
        }
    }
    if (!settle(s,t->location,t->offset,t->size)) return NULL;
    const uint32_t *reg=s->reg+((vertex?0x900:0x1a00)+32*unit)/4;
    uint32_t id[HEAD/4]={reg[0],reg[1],t->pitch,t->depth,vertex?0:reg[4],t->srgb,reg[6],0};
    Texture *old=NULL,*found=NULL;
    for (unsigned i=0;i<TEXTURES;i++) {
        Texture *e=g->texture+i;
        if (e->image && !memcmp(e->reg,id,sizeof id)) { found=e; break; }
        if (!old || !e->image || (old->image && e->used<old->used)) { if (!old || old->image) old=e; }
    }
    if (found && found->checked==g->epoch+1 && t->size>65536) { found->used=++g->clock; *rc=RSX_OK; return found->image; }
    uint64_t h=hash(t->data,t->size);
    if (found && found->hash==h) { found->checked=g->epoch+1; found->used=++g->clock; *rc=RSX_OK; return found->image; }
    Texture *e=found?found:old;
    int block=t->format>=6 && t->format<=8 && plain && !t->srgb && t->dimension==2 && !(t->width&3) && !(t->height&3);
    int precise=t->format>=16 && t->format!=23 && t->format!=29 && t->format!=30;
    GpuImageInfo info={block?(GpuFormat)(GPU_BC1+t->format-6):precise?GPU_RGBA32F:GPU_RGBA8,t->width,t->height,t->dimension==3?t->depth:1,t->levels,t->cube,0};
    if (!found) {
        if (e->image) g->device->image_free(g->device,e->image); else ++g->stats.textures;
        memset(e,0,sizeof *e);
        e->image=g->device->image(g->device,&info);
        if (!e->image) { *rc=RSX_LIMIT; return NULL; }
    }
    memcpy(e->reg,id,sizeof id);
    e->location=t->location; e->offset=t->offset; e->size=t->size; e->hash=h; e->checked=g->epoch+1; e->used=++g->clock;
    for (unsigned l=0;l<t->levels;l++) for (unsigned slice=0;slice<(t->cube?6u:1u);slice++) {
        size_t at,need; unsigned w,hh,pitch;
        rsx_level(t,l,slice,&at,&w,&hh,&pitch);
        if (block) {
            unsigned columns=(w+3)/4,rows=(hh+3)/4;
            need=(size_t)columns*rows*t->bytes;
            if (!buffer(g,need)) { *rc=RSX_LIMIT; return NULL; }
            for (unsigned y=0;y<rows;y++) memcpy(g->buffer+(size_t)y*columns*t->bytes,t->data+at+(size_t)y*pitch,(size_t)columns*t->bytes);
        } else {
            unsigned d=t->dimension==3?t->depth>>l:1,texel=precise?16:4; if (!d) d=1;
            need=(size_t)w*hh*d*texel;
            if (!buffer(g,need)) { *rc=RSX_LIMIT; return NULL; }
            uint8_t *o=g->buffer;
            if (t->format==5 && plain && !t->srgb && !t->swizzled && d==1) for (unsigned y=0;y<hh;y++) { // the common case
                const uint8_t *p=t->data+at+(size_t)y*pitch;
                for (unsigned x=0;x<w;x++,p+=4,o+=4) { o[0]=p[1]; o[1]=p[2]; o[2]=p[3]; o[3]=p[0]; }
            } else for (unsigned z=0;z<d;z++) for (unsigned y=0;y<hh;y++) for (unsigned x=0;x<w;x++,o+=texel) {
                float c[4]; rsx_texel(t,l,t->cube?slice:z,x,y,c); encode(info.format,c,o);
            }
        }
        ++g->stats.uploads; g->stats.upload_bytes+=need;
        if (!g->device->upload(g->device,e->image,l,slice,g->buffer,need)) return NULL;
    }
    *rc=RSX_OK;
    return e->image;
}

static GpuProgram *program(Rsx *s,const RsxProgram *p,const RsxShaderKey *key) {
    Gpu *g=s->gpu;
    unsigned slot=(unsigned)(hash((const uint8_t*)key,sizeof *key)^p->code_hash)%PROGRAMS;
    for (unsigned n=0;n<PROGRAMS;n++,slot=(slot+1)%PROGRAMS) {
        Program *e=g->program+slot;
        if (e->hash && e->hash==p->code_hash && e->fragment==p->fragment && !memcmp(&e->key,key,sizeof *key)) {
            if (e->words) { // compiling in the background
                const char *why=NULL;
                e->program=g->device->program(g->device,p->fragment,e->words,e->word_count,&why);
                if (!e->program && why==gpu_pending) { ++g->stats.waited; return NULL; }
                free(e->words); e->words=NULL;
                if (e->program) ++g->stats.compiled; else { strncpy(g->stats.last_fallback,why?why:"shader compiler",sizeof g->stats.last_fallback-1); e->bad=1; }
            }
            return e->program;
        }
        if (e->hash) continue;
        if (g->programs>=PROGRAMS*3/4) break;
        size_t words=0;
        const char *error=NULL;
        uint64_t start=platform_microseconds();
        uint32_t *w=(p->fragment?rsx_spirv_fragment:rsx_spirv_vertex)(p,key,&words,&error);
        e->hash=p->code_hash; e->fragment=p->fragment; e->key=*key;
        e->program=w?g->device->program(g->device,p->fragment,w,words,&error):NULL;
        int later=w && !e->program && error==gpu_pending;
        if (later) { e->words=w; e->word_count=words; } else free(w);
        ++g->programs; ++g->stats.programs;
        g->stats.compile_us+=platform_microseconds()-start;
        if (e->program) ++g->stats.compiled;
        else if (later) { ++g->stats.waited; strncpy(g->stats.last_fallback,error,sizeof g->stats.last_fallback-1); }
        else { strncpy(g->stats.last_fallback,error?error:"shader compiler",sizeof g->stats.last_fallback-1); e->bad=1; }
        return e->program;
    }
    // Full: start again. Titles with that many programs are rare.
    g->device->finish(g->device,&(uint64_t){0});
    for (unsigned i=0;i<PROGRAMS;i++) free(g->program[i].words);
    for (unsigned i=0;i<PROGRAMS;i++) if (g->program[i].program) g->device->program_free(g->device,g->program[i].program);
    memset(g->program,0,sizeof g->program); g->programs=0;
    return program(s,p,key);
}

static unsigned expand(Gpu *g,const RsxDraw *in,int flat,unsigned *topology) { // every primitive as an index list
    size_t most=(size_t)in->count*3+16;
    void *p=room(g->indices,&g->index_capacity,most*4);
    if (!p) return 0;
    uint32_t *o=g->indices=p;
    unsigned n=0,start=0,cut=0;
    *topology=in->primitive==1?GPU_POINTS:in->primitive<=4?GPU_LINES:GPU_TRIANGLES;
    #define TRI(a,b,c) do { unsigned q[3]={(a),(b),(c)}; if (flat) { unsigned l=q[2]; q[2]=q[1]; q[1]=q[0]; q[0]=l; } for (unsigned k=0;k<3;k++) o[n++]=start+q[k]; } while (0)
    #define LINE(a,b) do { o[n++]=start+(flat?(b):(a)); o[n++]=start+(flat?(a):(b)); } while (0)
    while (start<in->count) {
        while (cut<in->restarts && in->restart[cut]<=start) ++cut;
        unsigned end=cut<in->restarts?in->restart[cut]:in->count,c=end-start;
        switch (in->primitive) {
        case 1: for (unsigned i=0;i<c;i++) o[n++]=start+i; break;
        case 2: for (unsigned i=0;i+1<c;i+=2) LINE(i,i+1); break;
        case 3: case 4: for (unsigned i=0;i+1<c;i++) LINE(i,i+1); if (in->primitive==3 && c>2) LINE(c-1,0); break;
        case 5: for (unsigned i=0;i+2<c;i+=3) TRI(i,i+1,i+2); break;
        case 6: for (unsigned i=0;i+2<c;i++) if (i&1) TRI(i+1,i,i+2); else TRI(i,i+1,i+2); break;
        case 7: case 10: for (unsigned i=1;i+1<c;i++) TRI(0,i,i+1); break;
        case 8: for (unsigned i=0;i+3<c;i+=4) { TRI(i,i+1,i+2); TRI(i,i+2,i+3); } break;
        case 9: for (unsigned i=0;i+3<c;i+=2) { TRI(i,i+1,i+3); TRI(i,i+3,i+2); } break;
        }
        start=end;
        if (cut<in->restarts && in->restart[cut]==end) ++cut;
    }
    #undef TRI
    #undef LINE
    return n;
}
static int factor(unsigned v) { return v<2?(int)v:v>=0x300 && v<=0x308?(int)(2+v-0x300):v>=0x8001 && v<=0x8004?(int)(11+v-0x8001):-1; }
static int operation(unsigned e) { return e==0x8006?0:e==0x800a?1:e==0x800b?2:e==0x8007?3:e==0x8008?4:-1; }
static uint8_t stencil_operation(unsigned v) { return (uint8_t)(v==0?1:v==0x1e01?2:v==0x1e02?3:v==0x1e03?4:v==0x150a?5:v==0x8507?6:v==0x8508?7:0); }
static RsxStatus software(Rsx *s,const RsxDraw *in,const char *why) {
    Gpu *g=s->gpu;
    ++g->stats.fallbacks;
    strncpy(g->stats.last_fallback,why,sizeof g->stats.last_fallback-1);
    for (unsigned i=0;i<SURFACES;i++) if (g->surface[i].image && !write_back(s,g->surface+i)) return RSX_FAULT;
    RsxStatus rc=rsx_software.draw(s,in);
    RsxSurface t;
    if (!rsx_surface(s,&t)) for (unsigned i=0;i<SURFACES;i++) {
        Surface *f=g->surface+i;
        for (unsigned k=0;k<4;k++) if (t.targets>>k&1 && overlap(f,t.color[k].location,t.color[k].offset,(size_t)t.color[k].pitch*t.height)) f->stale=1;
        if (overlap(f,t.depth_location,t.depth_offset,(size_t)t.depth_pitch*t.height)) f->stale=1;
    }
    g->epoch++;
    return rc;
}
static RsxStatus draw(Rsx *s,const RsxDraw *in) {
    Gpu *g=s->gpu;
    RsxSurface t;
    RsxStatus rc=rsx_surface(s,&t);
    if (rc) return rc;
    if (R(0x1828)!=0x1b02 || R(0x182c)!=0x1b02) return rsx_unsupported(s,"polygon mode",(uint32_t[]){R(0x1828),R(0x182c),0,0});
    if (!t.targets && !((R(0xa74)|R(0x328))&1)) return RSX_OK;
    if (in->primitive==1 && R(0x1ee8)&1) return software(s,in,"point sprites");
    if (in->primitive>=2 && in->primitive<=4) return software(s,in,"lines"); // coverage differs between implementations
    static GpuDraw d;
    memset(&d,0,sizeof d);
    int flat=R(0x368)==0x1d00,wide=!s->touched[0x1d60>>2] || R(0x1d60)&0x40,depth_used=(R(0xa74)|R(0x328))&1;
    RsxShaderKey vk,fk;
    memset(&vk,0,sizeof vk); memset(&fk,0,sizeof fk);
    vk.flags=(uint8_t)((g->device->vulkan?RSX_FLAG_VULKAN:0)|(flat?RSX_FLAG_FLAT:0)|(in->primitive==1?RSX_FLAG_POINT:0));
    fk.flags=(uint8_t)((g->device->vulkan?RSX_FLAG_VULKAN:0)|(flat?RSX_FLAG_FLAT:0)|(R(0x142c)&1?RSX_FLAG_TWO_SIDE:0)|(wide?RSX_FLAG_WIDE:0)|
        (R(0x1d60)&0xe && depth_used?RSX_FLAG_DEPTH:0)|(s->touched[0x1d88>>2] && !(R(0x1d88)>>12&1)?RSX_FLAG_WPOS_FLIP:0));
    fk.targets=(uint8_t)t.targets;
    fk.alpha=R(0x304)&1?R(0x308)&7:7;
    if (s->fragment->inputs&8) switch (R(0x8cc)) { case 0x2601: fk.fog=1; break; case 0x804: fk.fog=5; break; case 0x800: fk.fog=2; break; case 0x802: fk.fog=6; break; case 0x801: fk.fog=3; break; case 0x803: fk.fog=7; break; }
    for (unsigned i=0;i<10;i++) if (s->fragment->inputs>>(4+i)&1 && R(0xb40+4*i)&1) fk.coord2|=(uint16_t)(1u<<i);
    static RsxFragmentUniform fu;
    static RsxVertexUniform vu;
    for (unsigned i=0;i<16;i++) if (s->fragment->textures>>i&1) {
        RsxTexture x;
        if (!(d.texture[i]=texture(s,i,0,&x,d.sampler+i,&rc))) return rc;
        fk.dimension[i]=x.cube?4:x.dimension==3?3:2;
        float *k=fu.scale[i]; k[0]=k[1]=k[2]=k[3]=1;
        if (!x.normalized && !x.cube) { k[0]=1/(float)x.width; k[1]=1/(float)x.height; }
    }
    for (unsigned i=0;i<4;i++) if (s->vertex->textures>>i&1) {
        RsxTexture x;
        if (!(d.vertex_texture[i]=texture(s,i,1,&x,d.vertex_sampler+i,&rc))) return rc;
        vk.dimension[i]=x.cube?4:x.dimension==3?3:2;
    }
    if (!(d.vertex=program(s,s->vertex,&vk))) return software(s,in,"vertex program");
    if (!(d.fragment=program(s,s->fragment,&fk))) return software(s,in,"fragment program");
    if (R(0x374)&1 && t.format!=11 && t.format!=12 && t.format!=13) d.logic=(uint8_t)(1+(R(0x378)&15));
    // Blending
    for (unsigned i=0;i<4;i++) if (t.targets>>i&1) {
        GpuBlend *b=d.blend+i;
        uint32_t m=R(0x324);
        b->mask=(uint8_t)(!i?(m>>16&1)|(m>>8&1)<<1|(m&1)<<2|(m>>24&1)<<3:(R(0x370)>>(4*i)>>1&1)|(R(0x370)>>(4*i)>>2&1)<<1|(R(0x370)>>(4*i)>>3&1)<<2|(R(0x370)>>(4*i)&1)<<3);
        if (!has_alpha(t.format)) b->mask&=7;
        b->enable=(uint8_t)((i?R(0x36c)>>i&1:R(0x310)&1));
        if (!b->enable) continue;
        int f[4]={factor(R(0x314)&65535),factor(R(0x318)&65535),factor(R(0x314)>>16),factor(R(0x318)>>16)},o[2]={operation(R(0x320)&65535),operation(R(0x320)>>16)};
        for (unsigned k=0;k<4;k++) if (f[k]<0) return rsx_unsupported(s,"blend function",(uint32_t[]){R(0x314),R(0x318),R(0x320),0});
        if (o[0]<0 || o[1]<0) return rsx_unsupported(s,"blend function",(uint32_t[]){R(0x314),R(0x318),R(0x320),0});
        b->source=(uint8_t)f[0]; b->destination=(uint8_t)f[1]; b->source_alpha=(uint8_t)f[2]; b->destination_alpha=(uint8_t)f[3]; b->color_op=(uint8_t)o[0]; b->alpha_op=(uint8_t)o[1];
    }
    uint32_t bc=R(0x31c);
    d.constant[0]=(float)(bc>>16&255)/255; d.constant[1]=(float)(bc>>8&255)/255; d.constant[2]=(float)(bc&255)/255; d.constant[3]=(float)(bc>>24)/255;
    // Targets last: texture reads may have flushed them.
    Surface *used[5]={0};
    for (unsigned i=0;i<4;i++) if (t.targets>>i&1) { if (!(used[i]=surface(s,&t,(int)i,0))) return RSX_FAULT; d.color[i]=used[i]->image; }
    if (depth_used) { if (!(used[4]=surface(s,&t,4,0))) return RSX_FAULT; d.depth=used[4]->image; }
    Surface *first=NULL;
    for (unsigned i=0;i<5;i++) if (used[i]) { if (!first) first=used[i]; else if (first->real_width!=used[i]->real_width || first->real_height!=used[i]->real_height) return software(s,in,"targets with different scales"); }
    for (unsigned i=0;i<16;i++) for (unsigned k=0;k<4;k++) if (d.texture[i] && d.texture[i]==d.color[k]) return software(s,in,"sampling the current target");
    d.width=first->real_width; d.height=first->real_height;
    float ratio[2]={(float)d.width/(float)t.width,(float)d.height/(float)t.height};
    unsigned box[4];
    rsx_scissor(s,&t,box);
    if (box[0]>=box[2] || box[1]>=box[3]) return RSX_OK;
    for (unsigned i=0;i<4;i++) d.box[i]=(unsigned)((float)box[i]*ratio[i&1]+.5f);
    // Uniforms. The viewport becomes part of the clip space position.
    float scale[4],offset[4];
    rsx_viewport(s,scale,offset);
    vu.scale[0]=scale[0]*2/(float)t.width; vu.scale[1]=scale[1]*2/(float)t.height; vu.scale[2]=scale[2]; vu.scale[3]=ratio[0];
    vu.offset[0]=offset[0]*2/(float)t.width-1; vu.offset[1]=offset[1]*2/(float)t.height-1; vu.offset[2]=offset[2]; vu.offset[3]=rsx_f(R(0x1ee0));
    vu.booleans=R(0x1ff8);
    memcpy(vu.constant,s->constant,sizeof vu.constant);
    fu.alpha_ref=(float)(R(0x30c)&255); fu.height=(float)(R(0x1d88)&0xfff); fu.window[0]=1/ratio[0]; fu.window[1]=1/ratio[1];
    fu.fog[0]=rsx_f(R(0x8d0)); fu.fog[1]=rsx_f(R(0x8d4));
    memcpy(fu.literal,s->fragment->literal,s->fragment->literals*16);
    d.uniform[0]=&vu; d.uniform_size[0]=sizeof vu; d.uniform[1]=&fu; d.uniform_size[1]=offsetof(RsxFragmentUniform,literal)+16*(s->fragment->literals+1);
    // Vertices: only the attributes the program reads
    d.attributes=(uint16_t)s->vertex->inputs;
    unsigned each=(unsigned)__builtin_popcount(d.attributes);
    if (!each) { d.attributes=1; each=1; }
    d.stride=16*each; d.vertex_count=in->count;
    if (!buffer(g,(size_t)d.stride*in->count)) return RSX_LIMIT;
    float *v=(float*)g->buffer;
    for (unsigned i=0;i<in->count;i++) for (unsigned a=0;a<16;a++) if (d.attributes>>a&1) { memcpy(v,in->attribute[i][a],16); v+=4; }
    d.vertices=(const float*)g->buffer;
    d.index_count=expand(g,in,flat,&d.topology);
    d.indices=g->indices;
    if (!d.index_count) return RSX_OK;
    // Fixed state
    d.depth_test=R(0xa74)&1; d.depth_write=d.depth_test && R(0xa70)&1; d.depth_function=R(0xa6c)&7;
    d.depth_clamp=!(R(0x1d78)&1 || !s->touched[0x1d78>>2]);
    d.stencil_test=R(0x328)&1 && t.depth_bytes==4;
    for (unsigned i=0;i<2;i++) {
        unsigned b=i && R(0x348)&1?0x34c:0x32c;
        d.stencil[i]=(GpuStencil){R(b+4)&7,stencil_operation(R(b+16)),stencil_operation(R(b+20)),stencil_operation(R(b+24)),(uint8_t)R(b),(uint8_t)R(b+8),(uint8_t)R(b+12)};
    }
    d.front_ccw=R(0x1834)!=0x900;
    if (R(0x183c)&1) { unsigned c=R(0x1830); d.cull_front=c==0x404 || c==0x408; d.cull_back=c==0x405 || c==0x408; }
    d.bias=R(0xa68)&1; d.bias_factor=rsx_f(R(0xa78)); d.bias_units=rsx_f(R(0xa7c));
    d.line_width=1;
    d.count_samples=R(0x17cc)&1;
    if (!g->device->draw(g->device,&d)) return rsx_unsupported(s,"GPU device lost",NULL);
    ++g->stats.draws;
    if (d.topology==GPU_TRIANGLES) s->counters.triangles+=d.index_count/3;
    for (unsigned i=0;i<4;i++) if (used[i]) drawn(s,used[i]);
    if (used[4] && (d.depth_write || d.stencil_test)) drawn(s,used[4]);
    return RSX_OK;
}
static RsxStatus clear(Rsx *s,uint32_t mask) {
    Gpu *g=s->gpu;
    RsxSurface t;
    unsigned b[4],q[4];
    RsxStatus rc=rsx_surface(s,&t);
    if (rc) return rc;
    rsx_scissor(s,&t,b);
    if (b[0]>=b[2] || b[1]>=b[3]) return RSX_OK;
    uint32_t v=R(0x1d90),zs=R(0x1d8c);
    for (unsigned i=0;i<5;i++) {
        if (i<4?!(t.targets>>i&1) || !(mask&0xf0):!(mask&3)) continue;
        int whole=!b[0] && !b[1] && b[2]==t.width && b[3]==t.height && (i<4?(mask&0xf0)==0xf0:(mask&3)==3 || t.depth_bytes==2);
        Surface *f=surface(s,&t,(int)i,whole);
        if (!f) return RSX_FAULT;
        for (unsigned k=0;k<4;k++) q[k]=(unsigned)((float)b[k]*(k&1?(float)f->real_height/(float)f->height:(float)f->real_width/(float)f->width)+.5f);
        if (i<4) {
            float c[4]={(float)(v>>16&255)/255,(float)(v>>8&255)/255,(float)(v&255)/255,has_alpha(t.format)?(float)(v>>24)/255:1};
            unsigned channels=(t.format==8 || t.format==16)?(mask>>4&7)|(mask>>7&1)<<3:15;
            if (!g->device->clear(g->device,f->image,q,channels,c,0,0)) return rsx_unsupported(s,"GPU device lost",NULL);
        } else {
            uint32_t depth=t.depth_bytes==2?(uint32_t)(((uint64_t)(zs&65535)*0xffffff+32767)/65535):zs>>8;
            if (!g->device->clear(g->device,f->image,q,mask&(t.depth_bytes==2?1:3),NULL,depth,zs&255)) return rsx_unsupported(s,"GPU device lost",NULL);
        }
        drawn(s,f);
    }
    return RSX_OK;
}
static void finish_samples(Rsx *s) {
    Gpu *g=s->gpu;
    uint64_t n=0;
    if (g->device->finish(g->device,&n) && n) s->counters.zpass+=(uint32_t)(n*10000/((uint64_t)g->scale*g->scale));
}
static void sync_all(Rsx *s) {
    Gpu *g=s->gpu;
    finish_samples(s);
    for (unsigned i=0;i<SURFACES;i++) if (g->surface[i].image) write_back(s,g->surface+i);
    ++g->epoch;
}
static void stored(Rsx *s,unsigned location,uint32_t offset,size_t bytes) {
    Gpu *g=s->gpu;
    if (g->busy) { touch_textures(g,location,offset,bytes); return; }
    for (unsigned i=0;i<SURFACES;i++) if (overlap(g->surface+i,location,offset,bytes)) g->surface[i].stale=1;
    touch_textures(g,location,offset,bytes);
}
static void destroy(Rsx *s) {
    Gpu *g=s->gpu;
    if (!g) return;
    GpuDevice *d=g->device;
    d->finish(d,&(uint64_t){0});
    gpu_upscaler_free(d,g->upscaler);
    for (unsigned i=0;i<SURFACES;i++) if (g->surface[i].image) d->image_free(d,g->surface[i].image);
    for (unsigned i=0;i<TEXTURES;i++) if (g->texture[i].image) d->image_free(d,g->texture[i].image);
    for (unsigned i=0;i<PROGRAMS;i++) free(g->program[i].words);
    for (unsigned i=0;i<PROGRAMS;i++) if (g->program[i].program) d->program_free(d,g->program[i].program);
    d->destroy(d);
    free(g->buffer); free(g->indices); free(g->frame); free(g);
    s->gpu=NULL;
}
const uint8_t *rsx_gpu_frame(Rsx *s,unsigned location,uint32_t offset,unsigned *width,unsigned *height) {
    Gpu *g=s->gpu;
    if (!g) return NULL;
    for (unsigned i=0;i<SURFACES;i++) {
        Surface *f=g->surface+i;
        if (!f->image || f->depth || f->stale || f->location!=location || f->offset!=offset || target_format(f->format)!=GPU_RGBA8) continue;
        size_t need=(size_t)f->real_width*f->real_height*4;
        void *p=room(g->frame,&g->frame_capacity,need);
        if (!p) return NULL;
        g->frame=p;
        if (!g->device->download(g->device,f->image,g->frame,need)) return NULL;
        *width=f->real_width; *height=f->real_height;
        return g->frame;
    }
    return NULL;
}
const void *rsx_gpu_stats(const Rsx *s) { return s->gpu?&((const Gpu*)s->gpu)->stats:NULL; }
static RsxBackend backend={"gpu",clear,draw,sync_all,NULL,stored,destroy};
// Rendered surfaces stay on the GPU: only memory transfers and explicit copies read them back.
static void order_only(Rsx *s,int samples) { if (samples) finish_samples(s); ++((Gpu*)s->gpu)->epoch; } // memory is looked at again
int rsx_gpu_present(Rsx *s,unsigned location,uint32_t offset,unsigned width,unsigned height,const GpuPresent *how) {
    Gpu *g=s->gpu;
    if (!g || !g->device->present) return -1;
    GpuPresent f=*how;
    for (unsigned i=0;i<SURFACES;i++) {
        Surface *k=g->surface+i;
        if (!k->image || k->depth || k->stale || k->location!=location || k->offset!=offset || target_format(k->format)!=GPU_RGBA8 || k->width<width || k->height<height) continue;
        f.image=k->image; f.width=width*k->real_width/k->width; f.height=height*k->real_height/k->height;
        ++g->stats.direct_frames;
        if (f.upscale) g->stats.upscaled+=gpu_upscale(g->device,&g->upscaler,&f,f.sharpness)!=0;
        return g->device->present(g->device,&f);
    }
    // Written by the CPU, a transfer or the software fallback: the picture comes from memory.
    sync_all(s);
    f.image=NULL; f.pixels=rsx_at(s,location,offset,(size_t)how->pitch*(height-1)+width*4); f.width=width; f.height=height; f.guest=1;
    if (!f.pixels) return 0;
    ++g->stats.copied_frames;
    if (f.upscale) g->stats.upscaled+=gpu_upscale(g->device,&g->upscaler,&f,f.sharpness)!=0;
    return g->device->present(g->device,&f);
}
void rsx_gpu_rescale(Rsx *s,unsigned scale) { // between frames
    Gpu *g=s->gpu;
    if (!g || g->scale==scale) return;
    sync_all(s);
    for (unsigned i=0;i<SURFACES;i++) if (g->surface[i].image) { g->device->image_free(g->device,g->surface[i].image); memset(g->surface+i,0,sizeof *g->surface); --g->stats.surfaces; }
    g->scale=scale;
}
void rsx_gpu_direct(Rsx *s,int on) { backend.order=on && s->gpu?order_only:NULL; }
int rsx_gpu_attach(Rsx *s,GpuDevice *d,unsigned scale) {
    if (!d) return 0;
    Gpu *g=calloc(1,sizeof *g);
    if (!g) { d->destroy(d); return 0; }
    if (s->backend->destroy) s->backend->destroy(s);
    g->device=d; g->scale=scale<25?25:scale>200?200:scale;
    backend.name=d->name;
    s->gpu=g; s->backend=&backend;
    return 1;
}
