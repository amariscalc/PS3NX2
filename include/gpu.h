// SPDX-License-Identifier: MIT
// What the RSX GPU backend needs from a graphics API. Implemented by Drako3D on
// the console and by Vulkan in the host tests, below the same translation code.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef enum { GPU_RGBA8, GPU_RGBA16F, GPU_RGBA32F, GPU_BC1, GPU_BC2, GPU_BC3, GPU_D24S8 } GpuFormat; // depth texels: stencil<<24 | depth
typedef struct GpuImage GpuImage;
typedef struct GpuProgram GpuProgram;
typedef struct { GpuFormat format; unsigned width,height,depth,levels,cube,render; } GpuImageInfo;
enum { GPU_WRAP_REPEAT, GPU_WRAP_MIRROR, GPU_WRAP_EDGE, GPU_WRAP_BORDER, GPU_WRAP_MIRROR_ONCE };
typedef struct { uint8_t wrap[3],min_linear,mag_linear,mip; float bias,min_lod,max_lod,border[4]; } GpuSampler; // mip: 0 none, 1 nearest, 2 linear
enum { GPU_POINTS, GPU_LINES, GPU_LINE_STRIP, GPU_TRIANGLES };
// Comparisons use 0..7: never less equal lequal greater notequal gequal always.
typedef struct { uint8_t function,fail,depth_fail,pass,mask,reference,compare_mask; } GpuStencil; // operations: 0 keep zero replace incr decr invert incr_wrap decr_wrap
typedef struct { uint8_t enable,color_op,alpha_op,source,destination,source_alpha,destination_alpha,mask; } GpuBlend;
// operations: add sub revsub min max. factors: zero one src 1-src sa 1-sa da 1-da dst 1-dst sat k 1-k ka 1-ka
typedef struct {
    GpuImage *color[4],*depth;
    unsigned width,height,box[4];       // target size and scissor: left top right bottom
    GpuProgram *vertex,*fragment;
    GpuImage *texture[16],*vertex_texture[4];
    GpuSampler sampler[16],vertex_sampler[4];
    const void *uniform[2]; size_t uniform_size[2]; // vertex, fragment
    const float *vertices; uint16_t attributes; unsigned stride,vertex_count; // four floats per attribute in use
    const uint32_t *indices; unsigned index_count,topology;
    uint8_t depth_test,depth_write,depth_function,depth_clamp,stencil_test,cull_front,cull_back,front_ccw,bias,count_samples;
    GpuStencil stencil[2];              // front, back
    GpuBlend blend[4];
    uint8_t logic;                      // 0 off, otherwise 1 + operation in the order of glLogicOp, instead of blending
    float constant[4],bias_factor,bias_units,line_width;
} GpuDraw;
// One frame for the screen: a rendered image, or pixels in memory, scaled into a rectangle.
typedef struct GpuPresent {
    GpuImage *image; unsigned width,height;             // part of the image that holds the frame
    const uint8_t *pixels; size_t pitch; int guest;     // without image. guest: big-endian XRGB, otherwise RGBA
    unsigned left,top,right,bottom;                     // on the screen, the rest stays black
    int upscale; unsigned sharpness;                    // 1: FSR 1 on the GPU, sharpness 0 to 100
    int linear; unsigned interval;                      // refreshes per frame: 1 is 60 FPS, 2 is 30
    const uint32_t *overlay; unsigned overlay_width,overlay_height,overlay_left,overlay_top; // RGBA with straight alpha, or NULL
} GpuPresent;
typedef struct GpuDevice GpuDevice;
struct GpuDevice {
    const char *name;
    int vulkan;                         // resource numbering of the shaders
    GpuImage *(*image)(GpuDevice *,const GpuImageInfo *);
    void (*image_free)(GpuDevice *,GpuImage *);       // waits for pending work
    int (*upload)(GpuDevice *,GpuImage *,unsigned level,unsigned slice,const void *,size_t);
    int (*download)(GpuDevice *,GpuImage *,void *,size_t); // level zero, tightly packed
    GpuProgram *(*program)(GpuDevice *,int fragment,const uint32_t *spirv,size_t words,const char **error);
    void (*program_free)(GpuDevice *,GpuProgram *);
    int (*clear)(GpuDevice *,GpuImage *,const unsigned box[4],unsigned mask,const float color[4],uint32_t depth,unsigned stencil); // depth images: mask 1 depth, 2 stencil
    int (*draw)(GpuDevice *,const GpuDraw *);
    int (*finish)(GpuDevice *,uint64_t *samples);     // waits, adds samples passed since the last call
    // Optional: the device owns the screen between open and close.
    int (*open)(GpuDevice *,void *window,unsigned width,unsigned height,unsigned buffers);
    int (*present)(GpuDevice *,const GpuPresent *);
    void (*destroy)(GpuDevice *);
};
typedef struct GpuUpscaler GpuUpscaler;
int gpu_upscale(GpuDevice *,GpuUpscaler **,GpuPresent *,unsigned sharpness); // see gpu_upscale.c. 0: present as it is
void gpu_upscaler_free(GpuDevice *,GpuUpscaler *);
extern const char gpu_pending[];         // the error of program() while a shader compiles in the background: ask again later
GpuDevice *gpu_drako_create(void);      // NULL when this build has no Drako3D or no shader compiler
extern char gpu_title[48];                // names the list of shaders that are loaded ahead
typedef struct { uint64_t waited,upscaled,draws,fallbacks,uploads,upload_bytes,downloads,compiled,compile_us,surface_hits,direct_frames,copied_frames,write_backs,write_back_bytes; unsigned programs,textures,surfaces; char last_fallback[64]; } GpuStats;
