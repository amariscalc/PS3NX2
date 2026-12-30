// SPDX-License-Identifier: MIT
// FSR 1 as shaders against the C version, on the Vulkan device of the host tests. Prints the times of both.
#include "gpu.h"
#include "platform.h"
#include "scale.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
GpuDevice *gpu_vulkan_create(void);
static void picture(uint8_t *p,unsigned w,unsigned h,unsigned seed) { // gradients, hard edges, text-like noise
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++,p+=4) {
        int dx=(int)x-(int)w/2,dy=(int)y-(int)h/2,in=dx*dx+dy*dy<(int)(h*h/9);
        unsigned v=(x*7+y*13)*2654435761u*(seed+1)>>24;
        p[0]=(uint8_t)(in?220:x*255/w); p[1]=(uint8_t)(x*3+y*2>w*2 && x*3+y*2<w*2+20?255:y*255/h); p[2]=(uint8_t)(x<w/5 && y<h/5?v:in?30:128); p[3]=255;
    }
}
int main(void) {
    GpuDevice *d=gpu_vulkan_create();
    if (!d) { puts("SKIP: no Vulkan device"); return 0; }
    GpuUpscaler *u=NULL; int bad=0;
    static const struct { unsigned w,h,W,H,sharp; } job[]={{640,360,1280,720,0},{640,360,1280,720,50},{853,480,1920,1080,50},{960,540,1920,1080,100},{1280,720,1920,1080,25},{1280,720,1280,720,75},{101,67,300,201,50}};
    for (unsigned i=0;i<sizeof job/sizeof *job;i++) {
        unsigned w=job[i].w,h=job[i].h,W=job[i].W,H=job[i].H;
        uint8_t *in=malloc((size_t)w*h*4),*cpu=malloc((size_t)W*H*4),*gpu=malloc((size_t)W*H*4);
        picture(in,w,h,i);
        upscale_image(cpu,(size_t)W*4,W,H,in,(size_t)w*4,w,h,0,job[i].sharp);
        uint64_t t0=platform_microseconds();
        for (unsigned n=0;n<4;n++) upscale_image(cpu,(size_t)W*4,W,H,in,(size_t)w*4,w,h,0,job[i].sharp);
        double cpu_ms=(double)(platform_microseconds()-t0)/4000,gpu_ms=0;
        for (unsigned n=0;n<5;n++) {
            GpuPresent f={.pixels=in,.pitch=(size_t)w*4,.width=w,.height=h,.right=W,.bottom=H};
            t0=platform_microseconds();
            if (!gpu_upscale(d,&u,&f,job[i].sharp) || !d->finish(d,&(uint64_t){0}) || !d->download(d,f.image,gpu,(size_t)W*H*4)) { printf("FAIL: %ux%u was not drawn\n",W,H); return 1; }
            if (n) gpu_ms+=(double)(platform_microseconds()-t0)/4000;
        }
        unsigned most=0,over=0; uint64_t sum=0;
        for (size_t k=0;k<(size_t)W*H*4;k++) { unsigned e=(unsigned)abs(cpu[k]-gpu[k]); sum+=e; over+=e>1; if (e>most) most=e; }
        // A texel on the threshold between the cheap and the full filter may take the other branch.
        int fail=over>(unsigned)(W*H/2000); bad|=fail;
        printf("%s: %4ux%-4u to %4ux%-4u sharpness %3u: largest difference %u, %u of %u values differ by more than 1, mean %.4f; CPU %.1f ms, %s %.1f ms with upload and download\n",fail?"FAIL":"PASS",w,h,W,H,job[i].sharp,most,over,W*H*4,(double)sum/((double)W*H*4),cpu_ms,d->name,gpu_ms);
        free(in); free(cpu); free(gpu);
    }
    gpu_upscaler_free(d,u); d->destroy(d);
    return bad;
}
