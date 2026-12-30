// SPDX-License-Identifier: MIT
// The spatial upscaler against known pictures: flat areas stay exact, edges keep
// more of their contrast than with bilinear scaling, and sharpening never leaves the range.
#include "platform.h"
#include "scale.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static double shape(double x,double y) { // disc, diagonal and a slope, all antialiased by distance
    double d=hypot(x-.35,y-.45)-.22,e=(x*.8+y*.6)-.95,v=.2;
    v+=.7/(1+exp(d*900)); v-=.15/(1+exp(-e*900));
    return v+.05*y;
}
static void picture(uint8_t *p,unsigned w,unsigned h) {
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        double s=0; for (int k=0;k<16;k++) s+=shape((x+(k%4+.5)/4)/w,(y+(k/4+.5)/4)/h); // sixteen samples per pixel
        uint8_t v=(uint8_t)(255*s/16+.5); uint8_t *o=p+4*((size_t)y*w+x); o[0]=v; o[1]=(uint8_t)(255-v); o[2]=(uint8_t)(v/2); o[3]=255;
    }
}
static double error(const uint8_t *a,const uint8_t *b,size_t n) { double s=0; for (size_t i=0;i<n;i++) if (i%4!=3) { double d=(double)a[i]-b[i]; s+=d*d; } return sqrt(s/((double)n*.75)); }
// Energy of horizontal steps: how much of the edges of the ideal picture survives.
static double edges(const uint8_t *a,unsigned w,unsigned h) { double s=0; for (unsigned y=0;y<h;y++) for (unsigned x=1;x<w;x++) { double d=(double)a[4*((size_t)y*w+x)]-a[4*((size_t)y*w+x-1)]; s+=d*d; } return s; }
int main(void) {
    enum { W=1280,H=720 };
    static const unsigned sizes[][2]={{640,360},{854,480},{960,540}};
    uint8_t *ideal=malloc(W*H*4),*out=malloc(W*H*4),*bil=malloc(W*H*4),*in=malloc(W*H*4);
    picture(ideal,W,H);
    int ok=1;
    for (unsigned i=0;i<3;i++) {
        unsigned w=sizes[i][0],h=sizes[i][1];
        picture(in,w,h);
        uint64_t t=platform_microseconds();
        ok&=upscale_image(out,W*4,W,H,in,w*4,w,h,0,0);
        uint64_t spent=platform_microseconds()-t;
        scale_image(bil,W*4,W,H,in,w*4,w,h,0,1);
        double a=error(out,ideal,W*H*4),b=error(bil,ideal,W*H*4);
        upscale_image(out,W*4,W,H,in,w*4,w,h,0,50);
        double c=error(out,ideal,W*H*4);
        printf("      %ux%u: RMS error %.3f edge adaptive, %.3f with sharpening, %.3f bilinear, %.1f ms\n",w,h,a,c,b,(double)spent/1000);
        double full=edges(ideal,W,H),ea=edges(bil,W,H)/full;
        upscale_image(out,W*4,W,H,in,w*4,w,h,0,0);
        double ee=edges(out,W,H)/full;
        printf("               edge energy %.1f %% edge adaptive, %.1f %% bilinear\n",100*ee,100*ea);
        // Bilinear wins on the error of nearly smooth pictures at small factors, not on edges.
        ok&=ee>ea && ee<1.2 && a<.6;
    }
    // Flat colour and guest byte order
    for (unsigned i=0;i<64*64;i++) { in[4*i]=0; in[4*i+1]=10; in[4*i+2]=200; in[4*i+3]=77; }
    ok&=upscale_image(out,W*4,W,H,in,256,64,64,1,100);
    for (unsigned i=0;i<W*H;i+=997) ok&=out[4*i]==10 && out[4*i+1]==200 && out[4*i+2]==77 && out[4*i+3]==255;
    platform_parallel_stop();
    printf("%s: spatial upscaler\n",ok?"PASS":"FAIL");
    return !ok;
}
