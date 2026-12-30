// SPDX-License-Identifier: MIT
// RSX command processor and state. Drawing goes through a backend: the software
// rasterizer is the reference, the Drako3D backend renders on the console GPU.
#pragma once
#include "ppu.h"
#include "rsx_shader.h"
#include "gpu.h"
enum { RSX_LOCAL=0, RSX_MAIN=1, RSX_IO_PAGES=512, RSX_BATCH=1<<20 };
typedef enum {
    RSX_OK, RSX_IDLE,        // FIFO empty
    RSX_WAIT,                // semaphore not released yet
    RSX_STARVED,             // the last packet is incomplete
    RSX_FAULT,               // address outside mapped memory
    RSX_UNSUPPORTED, RSX_LIMIT,
    RSX_FLIP, RSX_USER       // command consumed: the owner has to flip or raise the user interrupt
} RsxStatus;
typedef struct { float position[4],color[4][4],fog,point,tex[10][4]; } RsxVertex; // colors: front 0 1, back 0 1
typedef struct {
    uint64_t methods,draws,vertices,indices,triangles,fragments,texels,clears,transfers,transfer_bytes,semaphores,commands;
    uint32_t clipped,culled,programs,vertex_compiles,fragment_compiles,ignored,last_method,last_value,unknown;
    uint32_t zpass;
} RsxCounters;
typedef struct {
    unsigned location,format,bytes,width,height,depth,levels,pitch,swizzled,normalized,cube,dimension,border;
    unsigned wrap[3],min,mag,srgb;
    uint32_t offset,remap,border_color,filter,control;
    float bias,min_lod,max_lod;
    const uint8_t *data;
    size_t size;
    int plain;               // 2D ARGB8 without remapping or sRGB: the shortest path
    uint32_t level_at[13];   // plain textures only
} RsxTexture;
typedef struct Rsx Rsx;
typedef struct { // a draw after vertex fetch, before any shading
    unsigned primitive,count;
    const float (*attribute)[16][4]; // big enough for count vertices, NULL when only constants are used
    const uint32_t *restart;         // positions in the stream where a strip starts again
    unsigned restarts;
} RsxDraw;
typedef struct {
    const char *name;
    RsxStatus (*clear)(Rsx *,uint32_t mask);
    RsxStatus (*draw)(Rsx *,const RsxDraw *);
    void (*sync)(Rsx *);             // results must be visible to the CPU
    void (*order)(Rsx *,int samples); // a semaphore or report follows: a cheaper sync, NULL uses sync
    void (*stored)(Rsx *,unsigned location,uint32_t offset,size_t bytes); // memory changed outside draws
    void (*destroy)(Rsx *);
} RsxBackend;
struct Rsx {
    uint32_t reg[0x4000];
    uint8_t touched[0x4000];         // written by the title since reset
    uint32_t transform[RSX_VP_MAX*4],transform_at;
    RsxVec constant[512];
    unsigned constant_at;
    // Memory
    GuestMap *map;
    Ppu *cpu;                        // store notifications
    uint8_t *vram;
    uint32_t vram_size;
    uint16_t io[RSX_IO_PAGES];       // guest megabyte + 1 behind each I/O megabyte
    uint32_t label;                  // guest address of the label area
    // FIFO
    uint32_t get,put,ref,call;
    unsigned resume;                 // words of the current packet already consumed
    uint32_t flip_buffer,user_argument;
    // Vertices between BEGIN and END
    float current[16][4];            // attributes without an array
    float (*batch)[16][4];
    unsigned batch_count,batch_capacity,immediate;
    uint32_t *restarts;
    unsigned restart_count,restart_capacity;
    uint32_t *inline_words;
    unsigned inline_count,inline_capacity;
    // Programs
    RsxProgram *vertex,*fragment;
    int vertex_dirty;
    const RsxBackend *backend;
    void *gpu;
    RsxCounters counters;
    char error[96];                  // first unsupported feature, for the report
    uint32_t error_words[4];
    uint64_t (*timestamp)(void *);
    void *user;
    uint64_t work,work_limit;        // fragments, zero lifts the limit
};
Rsx *rsx_create(void);
void rsx_destroy(Rsx *);
// Executes up to budget packets. GET and PUT are I/O offsets.
RsxStatus rsx_run(Rsx *,unsigned budget);
RsxStatus rsx_method(Rsx *,uint32_t method,uint32_t value);
RsxStatus rsx_unsupported(Rsx *,const char *what,const uint32_t words[4]);
// Host pointer to a contiguous span, or NULL.
uint8_t *rsx_at(Rsx *,unsigned location,uint32_t offset,size_t bytes);
void rsx_stored(Rsx *,unsigned location,uint32_t offset,size_t bytes);
uint32_t rsx_io_address(const Rsx *,uint32_t offset); // guest address, or 0
int rsx_program(Rsx *);                  // decodes the active programs when they changed

// Fixed state helpers shared by the backends
typedef struct { unsigned format,bytes,width,height,swizzled,depth_format,depth_bytes,depth_pitch,depth_location,targets; uint32_t depth_offset;
    struct { unsigned location,pitch; uint32_t offset; } color[4]; } RsxSurface;
RsxStatus rsx_surface(Rsx *,RsxSurface *);
void rsx_viewport(const Rsx *,float scale[4],float offset[4]);
void rsx_scissor(const Rsx *,const RsxSurface *,unsigned box[4]); // left top right bottom
void rsx_pack_color(unsigned format,const float rgba[4],uint8_t *out);
void rsx_unpack_color(unsigned format,const uint8_t *in,float rgba[4]);
float rsx_f(uint32_t);

// Textures
RsxStatus rsx_texture(Rsx *,unsigned unit,int vertex,RsxTexture *);
void rsx_texel(const RsxTexture *,unsigned level,unsigned face_or_z,unsigned x,unsigned y,float rgba[4]); // unfiltered, remapped
void rsx_sample(const RsxTexture *,const float coord[4],float lod,float rgba[4]);
// Location of one level inside the texture data.
void rsx_level(const RsxTexture *,unsigned level,unsigned slice,size_t *offset,unsigned *width,unsigned *height,unsigned *pitch);
unsigned rsx_morton(unsigned x,unsigned y,unsigned w,unsigned h);

extern const RsxBackend rsx_software;
// GPU backend on top of a device, which it owns from then on. scale is the internal
// resolution in percent of the guest surfaces. Draws the GPU path cannot express
// run on the reference rasterizer instead.
struct GpuDevice; struct GpuImage;
int rsx_gpu_attach(Rsx *,struct GpuDevice *,unsigned scale);
const void *rsx_gpu_stats(const Rsx *);      // GpuStats, or NULL
// Pixels of a finished color surface at internal resolution, RGBA bytes. NULL when it is not on the GPU.
// Shows a display buffer without a copy through the CPU when the GPU holds it. -1: this device cannot, 0: failed.
int rsx_gpu_present(Rsx *,unsigned location,uint32_t offset,unsigned width,unsigned height,const GpuPresent *);
void rsx_gpu_rescale(Rsx *,unsigned percent); // new internal resolution, keeps the contents
void rsx_gpu_direct(Rsx *,int on);       // rendered surfaces return to guest memory only for transfers
const uint8_t *rsx_gpu_frame(Rsx *,unsigned location,uint32_t offset,unsigned *width,unsigned *height);
