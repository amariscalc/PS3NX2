// SPDX-License-Identifier: MIT
#include "scale.h"
#include <string.h>
enum { MOST=1920 };
static inline uint32_t load(const uint8_t *p,int guest) {
    if (guest) return 0xff000000u|(uint32_t)p[3]<<16|(uint32_t)p[2]<<8|p[1];
    return 0xff000000u|(uint32_t)p[2]<<16|(uint32_t)p[1]<<8|p[0];
}
static inline uint32_t mix(uint32_t a,uint32_t b,uint32_t t) { // t of 256, two channels at a time
    uint32_t x=((a&0xff00ff)*(256-t)+(b&0xff00ff)*t+0x800080)>>8&0xff00ff,y=((a>>8&0xff00ff)*(256-t)+(b>>8&0xff00ff)*t+0x800080)&0xff00ff00u;
    return x|y;
}
static void line(uint32_t *out,const uint8_t *in,unsigned width,unsigned w,int guest,int bilinear,const uint16_t *at,const uint16_t *part) {
    if (width==w) { for (unsigned x=0;x<width;x++) out[x]=load(in+4*x,guest); return; }
    if (!bilinear) { for (unsigned x=0;x<width;x++) out[x]=load(in+4*(size_t)at[x],guest); return; }
    for (unsigned x=0;x<width;x++) { unsigned k=at[x],n=k+1<w?k+1:k; out[x]=mix(load(in+4*(size_t)k,guest),load(in+4*(size_t)n,guest),part[x]); }
}
static void position(unsigned x,unsigned to,unsigned from,int bilinear,uint16_t *at,uint16_t *part) {
    if (!bilinear) { *at=(uint16_t)((uint64_t)x*from/to); *part=0; return; }
    int64_t v=((2*(int64_t)x+1)*from*128)/to-128; // center of the output pixel, in 1/256 of an input pixel
    if (v<0) v=0;
    if (v>((int64_t)from-1)*256) v=((int64_t)from-1)*256;
    *at=(uint16_t)(v>>8); *part=(uint16_t)(v&255);
}
void scale_image(uint8_t *out,size_t stride,unsigned width,unsigned height,const uint8_t *in,size_t pitch,unsigned w,unsigned h,int guest,int bilinear) {
    static uint16_t at[MOST],part[MOST];
    static uint32_t row[2][MOST];
    if (!w || !h || !width || !height || width>MOST) return;
    for (unsigned x=0;x<width;x++) position(x,width,w,bilinear,at+x,part+x);
    int held[2]={-1,-1};
    for (unsigned y=0;y<height;y++) {
        uint16_t top,t;
        position(y,height,h,bilinear,&top,&t);
        int want[2]={top,t && top+1u<h?top+1:top};
        uint32_t *have[2];
        for (int k=0;k<2;k++) {
            int slot=held[0]==want[k]?0:held[1]==want[k]?1:-1;
            if (slot<0) { slot=k && held[0]==want[0]?1:k?0:held[0]==want[1]?1:0; line(row[slot],in+(size_t)want[k]*pitch,width,w,guest,bilinear,at,part); held[slot]=want[k]; }
            have[k]=row[slot];
        }
        uint32_t *o=(uint32_t*)(void*)(out+(size_t)y*stride);
        if (want[0]==want[1]) memcpy(o,have[0],(size_t)width*4);
        else for (unsigned x=0;x<width;x++) o[x]=mix(have[0][x],have[1][x],t);
    }
}
