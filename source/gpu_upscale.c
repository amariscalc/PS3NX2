// SPDX-License-Identifier: MIT
// FSR 1 on the GPU: two full screen passes with the shaders of shaders/, on any GpuDevice.
#include "gpu.h"
#include "rsx_spirv.h"
#include "upscale_spv.inc"
#include <stdlib.h>
#include <string.h>
struct GpuUpscaler { GpuProgram *program[3]; int failed; GpuImage *input,*middle,*result; unsigned in_w,in_h,out_w,out_h; uint8_t *pixels; size_t room; };
void gpu_upscaler_free(GpuDevice *d,GpuUpscaler *u) {
    if (!u) return;
    for (unsigned i=0;i<3;i++) if (u->program[i]) d->program_free(d,u->program[i]);
    if (u->input) d->image_free(d,u->input);
    if (u->middle) d->image_free(d,u->middle);
    if (u->result) d->image_free(d,u->result);
    free(u->pixels); free(u);
}
static int programs(GpuDevice *d,GpuUpscaler *u) { // 1 ready, 0 later or never
    const struct { const uint32_t *w; size_t bytes; int fragment; } code[3]={{upscale_spv_2,sizeof upscale_spv_2,0},
        {d->vulkan?easu_spv_2:easu_spv_0,d->vulkan?sizeof easu_spv_2:sizeof easu_spv_0,1},{d->vulkan?rcas_spv_2:rcas_spv_0,d->vulkan?sizeof rcas_spv_2:sizeof rcas_spv_0,1}};
    int ready=1;
    for (unsigned i=0;i<3 && !u->failed;i++) if (!u->program[i]) {
        const char *why=NULL;
        u->program[i]=d->program(d,code[i].fragment,code[i].w,code[i].bytes/4,&why);
        if (!u->program[i]) { ready=0; if (why!=gpu_pending) u->failed=1; }
    }
    return ready && !u->failed;
}
static int pass(GpuDevice *d,GpuUpscaler *u,GpuProgram *fragment,GpuImage *from,unsigned w,unsigned h,GpuImage *to,unsigned out_w,unsigned out_h,float sharp) {
    static const float corner[12]={-1,-1,0,1, 3,-1,0,1, -1,3,0,1};
    static const uint32_t index[3]={0,1,2};
    const float block[8]={(float)w,(float)h,(float)out_w,(float)out_h,sharp,0,0,0};
    GpuDraw p={.color={to},.width=out_w,.height=out_h,.box={0,0,out_w,out_h},.vertex=u->program[0],.fragment=fragment,.texture={from},.uniform={block,block},.uniform_size={sizeof block,sizeof block},
        .vertices=corner,.attributes=1,.stride=16,.vertex_count=3,.indices=index,.index_count=3,.topology=GPU_TRIANGLES,.line_width=1};
    for (unsigned i=0;i<4;i++) p.blend[i].mask=15;
    p.sampler[0]=(GpuSampler){.wrap={GPU_WRAP_EDGE,GPU_WRAP_EDGE,GPU_WRAP_EDGE},.max_lod=0};
    return d->draw(d,&p);
}
// Scales the frame of *f to its rectangle on the screen. On success *f shows the new image one to one.
int gpu_upscale(GpuDevice *d,GpuUpscaler **state,GpuPresent *f,unsigned sharpness) {
    GpuUpscaler *u=*state;
    unsigned out_w=f->right-f->left,out_h=f->bottom-f->top,w=f->width,h=f->height;
    if (!u && !(u=*state=calloc(1,sizeof *u))) return 0;
    if (!out_w || !out_h || !w || !h || out_w>4096 || out_h>4096 || (f->image && w==out_w && h==out_h && !sharpness) || !programs(d,u)) return 0;
    const GpuImageInfo target={GPU_RGBA8,out_w,out_h,1,1,0,1};
    if (u->out_w!=out_w || u->out_h!=out_h) {
        if (u->middle) d->image_free(d,u->middle);
        if (u->result) d->image_free(d,u->result);
        u->middle=d->image(d,&target); u->result=d->image(d,&target); u->out_w=out_w; u->out_h=out_h;
    }
    if (!u->middle || !u->result) return 0;
    GpuImage *from=f->image;
    if (!from) { // a frame from memory
        if (u->in_w!=w || u->in_h!=h) { if (u->input) d->image_free(d,u->input); u->input=d->image(d,&(GpuImageInfo){GPU_RGBA8,w,h,1,1,0,0}); u->in_w=w; u->in_h=h; }
        size_t need=(size_t)w*h*4;
        if (u->room<need) { free(u->pixels); u->pixels=malloc(need); u->room=u->pixels?need:0; }
        if (!u->input || !u->pixels) return 0;
        for (unsigned y=0;y<h;y++) {
            const uint8_t *in=f->pixels+y*f->pitch; uint8_t *o=u->pixels+(size_t)y*w*4;
            if (!f->guest) memcpy(o,in,(size_t)w*4); else for (unsigned x=0;x<w;x++,o+=4,in+=4) { o[0]=in[1]; o[1]=in[2]; o[2]=in[3]; o[3]=255; }
        }
        if (!d->upload(d,u->input,0,0,u->pixels,need)) return 0;
        from=u->input;
    }
    if (w!=out_w || h!=out_h) { if (!pass(d,u,u->program[1],from,w,h,u->middle,out_w,out_h,0)) return 0; from=u->middle; }
    if (sharpness) { if (!pass(d,u,u->program[2],from,out_w,out_h,u->result,out_w,out_h,(float)(sharpness>100?100:sharpness)/100)) return 0; from=u->result; }
    f->image=from; f->pixels=NULL; f->width=out_w; f->height=out_h; f->linear=0;
    return 1;
}
