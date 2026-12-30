// SPDX-License-Identifier: MIT
// GPU device on Drako3D, built with WITH_DRAKO3D=1. Compiled shaders come from the
// SD card. New ones are compiled by libuam2rt when WITH_UAM2=1; without it their
// SPIR-V is written to shaders/pending for tools/compile_shaders.sh on a computer.
#include "gpu.h"
#ifdef PS3NX2_DRAKO3D
#include "rsx_spirv.h"
#include <switch.h>
#include <drako3d.h>
#ifdef PS3NX2_UAM2
#include <uam2rt.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
extern void ps3_trace(const char *,unsigned);
// Work is recorded into one of three segments. A segment is written again only after
// the fence of its last submission, so the CPU prepares a frame while the GPU draws another.
enum { SEGMENTS=3, ARENA=32<<20, COMMANDS=2<<20, DESCRIPTORS=4096, COUNTERS=2048, DRAWS=3000, SWAP_MOST=3 };
#define SHADERS "sdmc:/switch/PS3NX2/shaders"
struct GpuImage { DkMemBlock memory; DkImage image; GpuImageInfo info; DkImageFormat format; int rendered; };
struct GpuProgram { DkMemBlock memory; DkShader shader; void *control; };
typedef struct {
    GpuDevice api;
    DkDevice device; DkQueue queue; DkCmdBuf cb;
    DkMemBlock commands,arena,tables,counters;
    uint8_t *arena_cpu,*tables_cpu; DkGpuAddr arena_gpu,tables_gpu; size_t arena_at;
    unsigned descriptors,draws,counted,segment;
    struct { DkFence fence; int busy; unsigned counted; } ring[SEGMENTS];
    DkSwapchain swapchain; GpuImage *screen[SWAP_MOST],*overlay,*frame; unsigned screens,interval;
    uint64_t samples;
    int failed,compiler;
} Drako;
static void debug(void *u,const char *context,DkResult rc,const char *text) {
    if (rc!=DkResult_Success) ((Drako*)u)->failed=1;
    ps3_trace(context?context:"Drako3D",(unsigned)rc);
    if (text) ps3_trace(text,(unsigned)rc);
}
static void collect(Drako *v,unsigned i) { // results of a finished segment
    const uint8_t *p=(const uint8_t*)dkMemBlockGetCpuAddr(v->counters)+16*COUNTERS*i;
    for (unsigned k=0;k<v->ring[i].counted;k++) { uint64_t n; memcpy(&n,p+16*k,8); v->samples+=n; }
    v->ring[i].counted=0; v->ring[i].busy=0;
}
static void start(Drako *v) {
    unsigned i=v->segment;
    if (v->ring[i].busy) { if (dkFenceWait(&v->ring[i].fence,-1)!=DkResult_Success) v->failed=1; collect(v,i); }
    dkCmdBufClear(v->cb);
    dkCmdBufAddMemory(v->cb,v->commands,COMMANDS*i,COMMANDS);
    v->arena_cpu=(uint8_t*)dkMemBlockGetCpuAddr(v->arena)+(size_t)ARENA*i; v->arena_gpu=dkMemBlockGetGpuAddr(v->arena)+(size_t)ARENA*i;
    size_t table=DESCRIPTORS*(sizeof(DkImageDescriptor)+sizeof(DkSamplerDescriptor));
    v->tables_cpu=(uint8_t*)dkMemBlockGetCpuAddr(v->tables)+table*i; v->tables_gpu=dkMemBlockGetGpuAddr(v->tables)+table*i;
    v->arena_at=0; v->descriptors=v->draws=v->counted=0;
    dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_Shader|DkInvalidateFlags_Descriptors|DkInvalidateFlags_L2Cache);
    dkCmdBufBindImageDescriptorSet(v->cb,v->tables_gpu,DESCRIPTORS);
    dkCmdBufBindSamplerDescriptorSet(v->cb,v->tables_gpu+DESCRIPTORS*sizeof(DkImageDescriptor),DESCRIPTORS);
}
static void submit(Drako *v) {
    dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_L2Cache);
    dkCmdBufSignalFence(v->cb,&v->ring[v->segment].fence,true);
    DkCmdList list=dkCmdBufFinishList(v->cb);
    if (list) { dkQueueSubmitCommands(v->queue,list); v->ring[v->segment].busy=1; }
    v->ring[v->segment].counted=v->counted;
}
static int advance(Drako *v) { // submit and go on in the next segment
    if (v->failed) return 0;
    submit(v);
    dkQueueFlush(v->queue);
    if (dkQueueIsInErrorState(v->queue)) { v->failed=1; return 0; }
    v->segment=(v->segment+1)%SEGMENTS;
    start(v);
    return !v->failed;
}
static int flush(Drako *v) { // submit and wait for everything
    if (v->failed) return 0;
    submit(v);
    dkQueueWaitIdle(v->queue);
    if (dkQueueIsInErrorState(v->queue)) { v->failed=1; return 0; }
    for (unsigned i=0;i<SEGMENTS;i++) if (v->ring[i].busy) collect(v,i);
    v->segment=(v->segment+1)%SEGMENTS;
    start(v);
    return !v->failed;
}
static void *allocate(Drako *v,size_t n,DkGpuAddr *address) {
    if (n>ARENA) return NULL;
    v->arena_at=(v->arena_at+255)&~(size_t)255;
    if (v->arena_at+n>ARENA && !advance(v)) return NULL;
    void *p=v->arena_cpu+v->arena_at;
    *address=v->arena_gpu+v->arena_at;
    v->arena_at+=n;
    return p;
}
static DkMemBlock block(Drako *v,size_t n,uint32_t flags) {
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m,v->device,(uint32_t)((n+DK_MEMBLOCK_ALIGNMENT-1)&~(size_t)(DK_MEMBLOCK_ALIGNMENT-1)));
    if (flags) m.flags=flags;
    return dkMemBlockCreate(&m);
}
static GpuImage *image(GpuDevice *d,const GpuImageInfo *in) {
    Drako *v=(Drako*)d;
    static const DkImageFormat formats[]={DkImageFormat_RGBA8_Unorm,DkImageFormat_RGBA16_Float,DkImageFormat_RGBA32_Float,DkImageFormat_RGBA_BC1,DkImageFormat_RGBA_BC2,DkImageFormat_RGBA_BC3,DkImageFormat_Z24S8};
    GpuImage *m=calloc(1,sizeof *m);
    if (!m) return NULL;
    m->info=*in; m->format=in->render==2?DkImageFormat_RGBX8_Unorm:formats[in->format]; // the screen ignores alpha
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm,v->device);
    lm.type=in->cube?DkImageType_Cubemap:in->depth>1?DkImageType_3D:DkImageType_2D;
    lm.format=m->format; lm.mipLevels=in->levels;
    lm.flags=in->render==2?DkImageFlags_UsageRender|DkImageFlags_UsagePresent|DkImageFlags_Usage2DEngine|DkImageFlags_HwCompression:in->render?DkImageFlags_UsageRender|DkImageFlags_Usage2DEngine|DkImageFlags_HwCompression:in->format==GPU_RGBA8?DkImageFlags_Usage2DEngine:0;
    lm.dimensions[0]=in->width; lm.dimensions[1]=in->height; lm.dimensions[2]=in->depth>1?in->depth:0;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout,&lm);
    uint64_t size=dkImageLayoutGetSize(&layout);
    if (!size || size>256u<<20 || !(m->memory=block(v,size,DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image))) { free(m); return NULL; }
    dkImageInitialize(&m->image,&layout,m->memory,0);
    return m;
}
static void image_free(GpuDevice *d,GpuImage *m) { flush((Drako*)d); dkMemBlockDestroy(m->memory); free(m); }
static void extent(const GpuImage *m,unsigned level,unsigned slice,DkImageView *view,DkImageRect *rect) {
    unsigned w=m->info.width>>level,h=m->info.height>>level,z=m->info.depth>>level;
    dkImageViewDefaults(view,&m->image);
    view->mipLevelOffset=(uint8_t)level;
    if (m->info.cube) view->type=DkImageType_2DArray;
    *rect=(DkImageRect){0,0,m->info.cube?slice:0,w?w:1,h?h:1,m->info.cube?1:z?z:1};
}
static int upload(GpuDevice *d,GpuImage *m,unsigned level,unsigned slice,const void *data,size_t n) {
    Drako *v=(Drako*)d;
    DkGpuAddr at;
    void *p=allocate(v,n,&at);
    if (!p) return 0;
    memcpy(p,data,n);
    DkImageView view; DkImageRect rect; DkCopyBuf from={at,0,0};
    extent(m,level,slice,&view,&rect);
    dkCmdBufBarrier(v->cb,DkBarrier_Full,0);
    dkCmdBufCopyBufferToImage(v->cb,&from,&view,&rect,0);
    dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
    return !v->failed;
}
static int download(GpuDevice *d,GpuImage *m,void *data,size_t n) {
    Drako *v=(Drako*)d;
    DkGpuAddr at;
    void *p=allocate(v,n,&at);
    if (!p) return 0;
    DkImageView view; DkImageRect rect; DkCopyBuf to={at,0,0};
    extent(m,0,0,&view,&rect);
    dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
    dkCmdBufCopyImageToBuffer(v->cb,&view,&rect,&to,0);
    if (!flush(v)) return 0;
    memcpy(data,p,n); // the next segment has its own arena
    return 1;
}
static void *cached(uint64_t key,size_t *size) {
    char path[96];
    snprintf(path,sizeof path,SHADERS "/%016llx.dksh",(unsigned long long)key);
    FILE *f=fopen(path,"rb");
    if (!f) return NULL;
    void *p=NULL;
    long n=fseek(f,0,SEEK_END)?-1:ftell(f);
    if (n>=64 && n<=16<<20 && !fseek(f,0,SEEK_SET) && (p=malloc((size_t)n)) && fread(p,1,(size_t)n,f)!=(size_t)n) { free(p); p=NULL; }
    fclose(f);
    *size=p?(size_t)n:0;
    return p;
}
static void keep(uint64_t key,const char *end,const void *p,size_t n) {
    char path[96],part[96];
    mkdir(SHADERS,0777); mkdir(SHADERS "/pending",0777);
    snprintf(path,sizeof path,SHADERS "/%016llx%s",(unsigned long long)key,end); snprintf(part,sizeof part,SHADERS "/%016llx.tmp",(unsigned long long)key);
    if (*end=='-') snprintf(path,sizeof path,SHADERS "/pending/%016llx%s",(unsigned long long)key,end+1);
    FILE *f=fopen(part,"wb");
    if (!f) return;
    int ok=fwrite(p,1,n,f)==n;
    ok=!fclose(f) && ok;
    if (!ok || rename(part,path)) remove(part);
}
#ifdef PS3NX2_UAM2
// The compiler recurses deeply, so it gets a stack of its own.
typedef struct { Drako *device; const uint32_t *words; size_t count,size; int fragment; void *data; char *log; } Compile;
static void compile_thread(void *user) {
    Compile *c=user;
    if (!c->device->compiler) c->device->compiler=uam2rt_init();
    if (c->device->compiler) c->data=uam2rt_compile_spirv(c->words,c->count,c->fragment?Uam2rtStage_Fragment:Uam2rtStage_Vertex,"main",NULL,0,&c->size,&c->log);
}
#endif
static GpuProgram *program(GpuDevice *d,int fragment,const uint32_t *w,size_t words,const char **error) {
    Drako *v=(Drako*)d;
    uint64_t key=rsx_spirv_key(w,words,fragment);
    size_t size=0;
    uint8_t *data=cached(key,&size);
    if (!data) {
#ifdef PS3NX2_UAM2
        Compile c={v,w,words,0,fragment,NULL,NULL};
        Thread t;
        if (R_FAILED(threadCreate(&t,compile_thread,&c,NULL,8<<20,0x2c,-2))) { *error="shader compiler thread"; return NULL; }
        if (R_SUCCEEDED(threadStart(&t))) threadWaitForExit(&t);
        threadClose(&t);
        data=c.data; size=c.size;
        if (c.log) ps3_trace(c.log,0);
        free(c.log);
        if (data) keep(key,".dksh",data,size);
#else
        keep(key,fragment?"-.frag.spv":"-.vert.spv",w,words*4);
        *error="shader not compiled yet";
        return NULL;
#endif
    }
    *error="shader compiler";
    if (!data) return NULL;
    // DKSH: magic, header size, control size, code size, programs offset, program count
    uint32_t h[6];
    GpuProgram *p=NULL;
    *error="shader container";
    if (size<sizeof h) goto bad;
    memcpy(h,data,sizeof h);
    if (h[0]!=0x48534b44 || h[1]!=24 || h[2]>size || !h[3] || h[3]!=size-h[2] || h[5]!=1 || h[4]<24 || h[4]>h[2]-64) goto bad;
    if (!(p=calloc(1,sizeof *p)) || !(p->memory=block(v,h[3]+DK_SHADER_CODE_UNUSABLE_SIZE,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code))) goto bad;
    memcpy(dkMemBlockGetCpuAddr(p->memory),data+h[2],h[3]);
    DkShaderMaker m;
    dkShaderMakerDefaults(&m,p->memory,0);
    m.control=data;
    dkShaderInitialize(&p->shader,&m);
    if (!dkShaderIsValid(&p->shader) || dkShaderGetStage(&p->shader)!=(fragment?DkStage_Fragment:DkStage_Vertex)) goto bad;
    p->control=data;
    dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_Shader);
    return p;
bad:
    if (p && p->memory) dkMemBlockDestroy(p->memory);
    free(p); free(data);
    return NULL;
}
static void program_free(GpuDevice *d,GpuProgram *p) { flush((Drako*)d); dkMemBlockDestroy(p->memory); free(p->control); free(p); }
static int clear(GpuDevice *d,GpuImage *m,const unsigned b[4],unsigned mask,const float color[4],uint32_t depth,unsigned stencil) {
    Drako *v=(Drako*)d;
    if (++v->draws>=DRAWS && !advance(v)) return 0;
    DkImageView view;
    dkImageViewDefaults(&view,&m->image);
    DkScissor box={b[0],b[1],b[2]-b[0],b[3]-b[1]};
    int is_depth=m->info.format==GPU_D24S8;
    const DkImageView *target=&view;
    dkCmdBufBindRenderTargets(v->cb,&target,is_depth?0:1,is_depth?&view:NULL);
    dkCmdBufSetScissors(v->cb,0,&box,1);
    if (is_depth) dkCmdBufClearDepthStencil(v->cb,mask&1,(float)((double)depth/0xffffff),mask&2?255:0,(uint8_t)stencil);
    else dkCmdBufClearColor(v->cb,0,mask,color);
    m->rendered=1;
    return !v->failed;
}
static DkResHandle texture(Drako *v,GpuImage *m,const GpuSampler *s) {
    static const DkWrapMode wrap[]={DkWrapMode_Repeat,DkWrapMode_MirroredRepeat,DkWrapMode_ClampToEdge,DkWrapMode_ClampToBorder,DkWrapMode_MirrorClampToEdge};
    DkImageView view;
    dkImageViewDefaults(&view,&m->image);
    DkSampler o;
    dkSamplerDefaults(&o);
    o.minFilter=s->min_linear?DkFilter_Linear:DkFilter_Nearest; o.magFilter=s->mag_linear?DkFilter_Linear:DkFilter_Nearest;
    o.mipFilter=s->mip==2?DkMipFilter_Linear:s->mip?DkMipFilter_Nearest:DkMipFilter_None;
    for (unsigned i=0;i<3;i++) o.wrapMode[i]=wrap[s->wrap[i]];
    o.lodBias=s->bias; o.lodClampMin=s->min_lod; o.lodClampMax=s->max_lod;
    for (unsigned i=0;i<4;i++) o.borderColor[i].value_f=s->border[i];
    unsigned n=v->descriptors++;
    dkImageDescriptorInitialize((DkImageDescriptor*)v->tables_cpu+n,&view,false,false);
    dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(v->tables_cpu+DESCRIPTORS*sizeof(DkImageDescriptor))+n,&o);
    return dkMakeTextureHandle(n,n);
}
static int draw(GpuDevice *g,const GpuDraw *d) {
    Drako *v=(Drako*)g;
    size_t vertices=(size_t)d->stride*d->vertex_count,indices=4*(size_t)d->index_count,all=vertices+indices+d->uniform_size[0]+d->uniform_size[1]+2048;
    // Everything a draw refers to has to come from the same list.
    if (++v->draws>=DRAWS || v->descriptors+20>DESCRIPTORS || v->arena_at+all>ARENA || v->counted==COUNTERS) if (!advance(v)) return 0;
    DkGpuAddr va,ia,ua[2];
    void *p;
    if (!(p=allocate(v,vertices,&va))) return 0;
    memcpy(p,d->vertices,vertices);
    if (!(p=allocate(v,indices,&ia))) return 0;
    memcpy(p,d->indices,indices);
    for (unsigned i=0;i<2;i++) { if (!(p=allocate(v,(d->uniform_size[i]+255)&~(size_t)255,ua+i))) return 0; memcpy(p,d->uniform[i],d->uniform_size[i]); }
    int wait=0;
    for (unsigned i=0;i<20;i++) { GpuImage *m=i<16?d->texture[i]:d->vertex_texture[i-16]; if (m && m->rendered) { wait=1; m->rendered=0; } }
    if (wait) dkCmdBufBarrier(v->cb,DkBarrier_Fragments,DkInvalidateFlags_Image);
    DkImageView view[5]; const DkImageView *color[4]={0};
    unsigned colors=0;
    for (unsigned i=0;i<4;i++) if (d->color[i]) { dkImageViewDefaults(view+i,&d->color[i]->image); color[i]=view+i; colors=i+1; d->color[i]->rendered=1; }
    if (d->depth) { dkImageViewDefaults(view+4,&d->depth->image); d->depth->rendered=1; }
    dkCmdBufBindRenderTargets(v->cb,color,colors,d->depth?view+4:NULL);
    DkViewport port={0,0,(float)d->width,(float)d->height,0,1};
    dkCmdBufSetViewports(v->cb,0,&port,1);
    DkScissor box={d->box[0],d->box[1],d->box[2]-d->box[0],d->box[3]-d->box[1]};
    dkCmdBufSetScissors(v->cb,0,&box,1);
    const DkShader *stages[]={&d->vertex->shader,&d->fragment->shader};
    dkCmdBufBindShaders(v->cb,DkStageFlag_GraphicsMask,stages,2);
    DkBufExtents u={ua[0],(uint32_t)((d->uniform_size[0]+255)&~(size_t)255)};
    dkCmdBufBindUniformBuffers(v->cb,DkStage_Vertex,0,&u,1);
    u=(DkBufExtents){ua[1],(uint32_t)((d->uniform_size[1]+255)&~(size_t)255)};
    dkCmdBufBindUniformBuffers(v->cb,DkStage_Fragment,0,&u,1);
    for (unsigned i=0;i<16;i++) if (d->texture[i]) { DkResHandle h=texture(v,d->texture[i],d->sampler+i); dkCmdBufBindTextures(v->cb,DkStage_Fragment,i,&h,1); }
    for (unsigned i=0;i<4;i++) if (d->vertex_texture[i]) { DkResHandle h=texture(v,d->vertex_texture[i],d->vertex_sampler+i); dkCmdBufBindTextures(v->cb,DkStage_Vertex,i,&h,1); }
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.depthClampEnable=d->depth_clamp; rs.cullMode=(DkFace)((d->cull_front?DkFace_Front:0)|(d->cull_back?DkFace_Back:0));
    rs.frontFace=d->front_ccw?DkFrontFace_CCW:DkFrontFace_CW; rs.provokingVertex=DkProvokingVertex_First;
    rs.depthBiasEnableMask=d->bias?DkPolygonFlag_All:0;
    dkCmdBufBindRasterizerState(v->cb,&rs);
    if (d->bias) dkCmdBufSetDepthBias(v->cb,d->bias_units,0,d->bias_factor);
    static const DkStencilOp so[]={DkStencilOp_Keep,DkStencilOp_Zero,DkStencilOp_Replace,DkStencilOp_Incr,DkStencilOp_Decr,DkStencilOp_Invert,DkStencilOp_IncrWrap,DkStencilOp_DecrWrap};
    const GpuStencil *f=d->stencil,*b=d->stencil+1;
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable=d->depth_test; ds.depthWriteEnable=d->depth_write; ds.stencilTestEnable=d->stencil_test; ds.depthCompareOp=(DkCompareOp)(d->depth_function+1);
    ds.stencilFrontFailOp=so[f->fail]; ds.stencilFrontPassOp=so[f->pass]; ds.stencilFrontDepthFailOp=so[f->depth_fail]; ds.stencilFrontCompareOp=(DkCompareOp)(f->function+1);
    ds.stencilBackFailOp=so[b->fail]; ds.stencilBackPassOp=so[b->pass]; ds.stencilBackDepthFailOp=so[b->depth_fail]; ds.stencilBackCompareOp=(DkCompareOp)(b->function+1);
    dkCmdBufBindDepthStencilState(v->cb,&ds);
    if (d->stencil_test) { dkCmdBufSetStencil(v->cb,DkFace_Front,f->mask,f->reference,f->compare_mask); dkCmdBufSetStencil(v->cb,DkFace_Back,b->mask,b->reference,b->compare_mask); }
    static const DkBlendFactor bf[]={DkBlendFactor_Zero,DkBlendFactor_One,DkBlendFactor_SrcColor,DkBlendFactor_InvSrcColor,DkBlendFactor_SrcAlpha,DkBlendFactor_InvSrcAlpha,DkBlendFactor_DstAlpha,DkBlendFactor_InvDstAlpha,
        DkBlendFactor_DstColor,DkBlendFactor_InvDstColor,DkBlendFactor_SrcAlphaSaturate,DkBlendFactor_ConstColor,DkBlendFactor_InvConstColor,DkBlendFactor_ConstAlpha,DkBlendFactor_InvConstAlpha};
    DkColorState cs; DkColorWriteState cw; DkBlendState bs[4];
    dkColorStateDefaults(&cs); dkColorWriteStateDefaults(&cw);
    for (unsigned i=0;i<4;i++) {
        const GpuBlend *k=d->blend+i;
        dkBlendStateDefaults(bs+i);
        dkColorStateSetBlendEnable(&cs,i,k->enable && d->color[i]); dkColorWriteStateSetMask(&cw,i,k->mask);
        if (k->enable) { dkBlendStateSetOps(bs+i,(DkBlendOp)(k->color_op+1),(DkBlendOp)(k->alpha_op+1)); dkBlendStateSetFactors(bs+i,bf[k->source],bf[k->destination],bf[k->source_alpha],bf[k->destination_alpha]); }
    }
    dkCmdBufBindColorState(v->cb,&cs); dkCmdBufBindColorWriteState(v->cb,&cw); dkCmdBufBindBlendStates(v->cb,0,bs,4);
    dkCmdBufSetBlendConst(v->cb,d->constant[0],d->constant[1],d->constant[2],d->constant[3]);
    DkVtxAttribState at[16];
    memset(at,0,sizeof at);
    unsigned n=0;
    for (unsigned i=0;i<16;i++) {
        at[i].size=DkVtxAttribSize_4x32; at[i].type=DkVtxAttribType_Float;
        if (d->attributes>>i&1) at[i].offset=16*n++; else at[i].isFixed=1;
    }
    DkVtxBufferState vs={d->stride,0};
    DkBufExtents vb={va,(uint32_t)vertices};
    dkCmdBufBindVtxAttribState(v->cb,at,16); dkCmdBufBindVtxBufferState(v->cb,&vs,1); dkCmdBufBindVtxBuffers(v->cb,0,&vb,1);
    dkCmdBufBindIdxBuffer(v->cb,DkIdxFormat_Uint32,ia);
    if (d->count_samples) dkCmdBufResetCounter(v->cb,DkCounter_SamplesPassed);
    static const DkPrimitive primitives[]={DkPrimitive_Points,DkPrimitive_Lines,DkPrimitive_LineStrip,DkPrimitive_Triangles};
    dkCmdBufDrawIndexed(v->cb,primitives[d->topology],d->index_count,1,0,0,0);
    if (d->count_samples) dkCmdBufReportCounter(v->cb,DkCounter_SamplesPassed,dkMemBlockGetGpuAddr(v->counters)+16*(COUNTERS*v->segment+v->counted++));
    return !v->failed;
}
// ---- Screen
static void close_screen(Drako *v) {
    dkQueueWaitIdle(v->queue);
    if (v->swapchain) dkSwapchainDestroy(v->swapchain);
    v->swapchain=NULL;
    for (unsigned i=0;i<v->screens;i++) image_free(&v->api,v->screen[i]);
    if (v->overlay) image_free(&v->api,v->overlay);
    if (v->frame) image_free(&v->api,v->frame);
    v->overlay=v->frame=NULL; v->screens=0;
}
static int open_screen(GpuDevice *d,void *window,unsigned width,unsigned height,unsigned buffers) {
    Drako *v=(Drako*)d;
    const DkImage *images[SWAP_MOST];
    if (buffers<2) buffers=2; else if (buffers>SWAP_MOST) buffers=SWAP_MOST;
    for (unsigned i=0;i<buffers;i++) {
        if (!(v->screen[i]=image(d,&(GpuImageInfo){GPU_RGBA8,width,height,1,1,0,2}))) { close_screen(v); return 0; }
        images[v->screens++]=&v->screen[i]->image;
    }
    DkSwapchainMaker m;
    dkSwapchainMakerDefaults(&m,v->device,window,images,buffers);
    if (!(v->swapchain=dkSwapchainCreate(&m)) || v->failed) { close_screen(v); return 0; }
    dkSwapchainSetSwapInterval(v->swapchain,v->interval=1);
    return 1;
}
static GpuImage *staged(Drako *v,GpuImage **slot,unsigned w,unsigned h) { // an image that keeps its size between frames
    if (*slot && (*slot)->info.width==w && (*slot)->info.height==h) return *slot;
    if (*slot) image_free(&v->api,*slot);
    return *slot=image(&v->api,&(GpuImageInfo){GPU_RGBA8,w,h,1,1,0,0});
}
static int present(GpuDevice *d,const GpuPresent *f) {
    Drako *v=(Drako*)d;
    if (!v->swapchain || v->failed) return 0;
    GpuImage *from=f->image;
    unsigned w=f->width,h=f->height;
    if (!from) { // a frame from memory goes through the same path
        DkGpuAddr at;
        uint8_t *p;
        if (!(from=staged(v,&v->frame,w,h)) || !(p=allocate(v,(size_t)w*h*4,&at))) return 0;
        for (unsigned y=0;y<h;y++) {
            const uint8_t *in=f->pixels+y*f->pitch;
            if (!f->guest) memcpy(p+(size_t)y*w*4,in,(size_t)w*4);
            else for (unsigned x=0;x<w;x++) { uint8_t *o=p+4*((size_t)y*w+x); o[0]=in[4*x+1]; o[1]=in[4*x+2]; o[2]=in[4*x+3]; o[3]=255; }
        }
        DkImageView view; DkImageRect rect; DkCopyBuf buffer={at,0,0};
        extent(from,0,0,&view,&rect);
        dkCmdBufCopyBufferToImage(v->cb,&buffer,&view,&rect,0);
    }
    if (f->overlay) {
        size_t n=(size_t)f->overlay_width*f->overlay_height*4;
        if (!staged(v,&v->overlay,f->overlay_width,f->overlay_height) || !upload(d,v->overlay,0,0,f->overlay,n)) return 0;
    }
    if (f->interval && f->interval!=v->interval) dkSwapchainSetSwapInterval(v->swapchain,v->interval=f->interval);
    int slot=dkQueueAcquireImage(v->queue,v->swapchain); // the queue waits for the image, not the CPU
    if (slot<0 || (unsigned)slot>=v->screens) return 0;
    GpuImage *to=v->screen[slot];
    DkImageView a,b;
    dkImageViewDefaults(&a,&from->image); dkImageViewDefaults(&b,&to->image);
    dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
    if (f->left || f->top || f->right<to->info.width || f->bottom<to->info.height) {
        static const float black[4]={0,0,0,1};
        DkScissor all={0,0,to->info.width,to->info.height};
        const DkImageView *target=&b;
        dkCmdBufBindRenderTargets(v->cb,&target,1,NULL);
        dkCmdBufSetScissors(v->cb,0,&all,1);
        dkCmdBufClearColor(v->cb,0,DkColorMask_RGBA,black);
        dkCmdBufBarrier(v->cb,DkBarrier_Fragments,0);
    }
    DkImageRect source={0,0,0,w,h,1},target={f->left,f->top,0,f->right-f->left,f->bottom-f->top,1};
    dkCmdBufBlitImage(v->cb,&a,&source,&b,&target,f->linear?DkBlitFlag_FilterLinear:DkBlitFlag_FilterNearest,0);
    if (f->overlay) {
        DkImageView o; DkImageRect all={0,0,0,f->overlay_width,f->overlay_height,1},corner={f->overlay_left,f->overlay_top,0,f->overlay_width,f->overlay_height,1};
        dkImageViewDefaults(&o,&v->overlay->image);
        dkCmdBufBarrier(v->cb,DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
        dkCmdBufBlitImage(v->cb,&o,&all,&b,&corner,DkBlitFlag_ModeAlphaBlend,0);
    }
    if (from->info.render) from->rendered=1;
    submit(v);
    dkQueuePresentImage(v->queue,v->swapchain,slot);
    if (dkQueueIsInErrorState(v->queue)) { v->failed=1; return 0; }
    v->segment=(v->segment+1)%SEGMENTS;
    start(v);
    return !v->failed;
}
static int finish(GpuDevice *d,uint64_t *samples) {
    Drako *v=(Drako*)d;
    int ok=!v->draws || flush(v);
    *samples+=v->samples; v->samples=0;
    return ok && !v->failed;
}
static void destroy(GpuDevice *d) {
    Drako *v=(Drako*)d;
    if (v->queue) { if (v->cb && v->arena) close_screen(v); dkQueueWaitIdle(v->queue); dkQueueDestroy(v->queue); }
    if (v->cb) dkCmdBufDestroy(v->cb);
    DkMemBlock all[]={v->commands,v->arena,v->tables,v->counters};
    for (unsigned i=0;i<4;i++) if (all[i]) dkMemBlockDestroy(all[i]);
    if (v->device) dkDeviceDestroy(v->device);
#ifdef PS3NX2_UAM2
    if (v->compiler) uam2rt_exit();
#endif
    free(v);
}
GpuDevice *gpu_drako_create(void) {
    Drako *v=calloc(1,sizeof *v);
    if (!v) return NULL;
    v->api=(GpuDevice){"Drako3D",0,image,image_free,upload,download,program,program_free,clear,draw,finish,open_screen,present,destroy};
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dm.userData=v; dm.cbDebug=debug;
    dm.flags=DkDeviceFlags_DepthZeroToOne|DkDeviceFlags_OriginUpperLeft|DkDeviceFlags_YAxisPointsDown; // the conventions of the translated shaders
    if (!(v->device=dkDeviceCreate(&dm))) goto fail;
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm,v->device);
    qm.flags=DkQueueFlags_Graphics|DkQueueFlags_MediumPrio|DkQueueFlags_DisableZcull; // depth images are rewritten by copies
    if (!(v->queue=dkQueueCreate(&qm))) goto fail;
    v->commands=block(v,SEGMENTS*COMMANDS,0); v->arena=block(v,(size_t)SEGMENTS*ARENA,0); v->tables=block(v,SEGMENTS*DESCRIPTORS*(sizeof(DkImageDescriptor)+sizeof(DkSamplerDescriptor)),0);
    v->counters=block(v,SEGMENTS*COUNTERS*16,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuUncached);
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm,v->device);
    v->cb=dkCmdBufCreate(&cm);
    if (v->failed || !v->commands || !v->arena || !v->tables || !v->counters || !v->cb) goto fail;
    start(v);
    return &v->api;
fail:
    destroy(&v->api);
    return NULL;
}
#else
GpuDevice *gpu_drako_create(void) { return NULL; }
#endif
