// SPDX-License-Identifier: MIT
// Edge adaptive spatial upscaling and contrast adaptive sharpening for frames that
// are presented through the CPU. A C implementation of the algorithms AMD published
// as FidelityFX Super Resolution 1 (EASU and RCAS, MIT license). Works on RGBA.
#include "scale.h"
#include "platform.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
    const uint8_t *in; size_t pitch; unsigned w,h;
    uint8_t *out; size_t stride; unsigned width,height;
    float sharp; int bands;
} Job;
static inline float rcp(float x) { return 1.f/x; }
static inline float sat(float x) { return x<0?0:x>1?1:x; }
static inline const uint8_t *at(const Job *j,int x,int y) {
    x=x<0?0:x>=(int)j->w?(int)j->w-1:x; y=y<0?0:y>=(int)j->h?(int)j->h-1:y;
    return j->in+(size_t)y*j->pitch+4*(size_t)x;
}
static inline float luma(const uint8_t *p) { return (float)p[2]*(.5f/255)+(float)p[0]*(.5f/255)+(float)p[1]*(1.f/255); }
typedef struct { float x,y,length; } Edge;
static inline void direction(Edge *e,float weight,float a,float b,float c,float d,float f) { // up, left, center, right, down
    float dc=d-c,cb=c-b,x=d-b,lx=fmaxf(fabsf(dc),fabsf(cb));
    e->x+=x*weight;
    lx=lx>0?sat(fabsf(x)*rcp(lx)):0; e->length+=lx*lx*weight;
    float ec=f-c,ca=c-a,y=f-a,ly=fmaxf(fabsf(ec),fabsf(ca));
    e->y+=y*weight;
    ly=ly>0?sat(fabsf(y)*rcp(ly)):0; e->length+=ly*ly*weight;
}
static void enlarge(void *user,unsigned band) {
    const Job *j=user;
    static const int8_t tap[12][2]={{0,-1},{1,-1},{-1,1},{0,1},{0,0},{-1,0},{1,1},{2,1},{2,0},{1,0},{1,2},{0,2}}; // b c i j f e k l h g o n
    unsigned from=j->height*band/(unsigned)j->bands,to=j->height*(band+1)/(unsigned)j->bands;
    float sx=(float)j->w/(float)j->width,sy=(float)j->h/(float)j->height;
    for (unsigned y=from;y<to;y++) {
        uint8_t *o=j->out+(size_t)y*j->stride;
        float py=((float)y+.5f)*sy-.5f,fy=floorf(py); py-=fy;
        for (unsigned x=0;x<j->width;x++,o+=4) {
            float px=((float)x+.5f)*sx-.5f,fx=floorf(px); px-=fx;
            const uint8_t *p[12]; float l[12];
            for (unsigned k=0;k<12;k++) { p[k]=at(j,(int)fx+tap[k][0],(int)fy+tap[k][1]); l[k]=luma(p[k]); }
            enum { B,C,I,J,F,E,K,L,H,G,O,N };
            float least=l[0],most=l[0];
            for (unsigned k=1;k<12;k++) { least=fminf(least,l[k]); most=fmaxf(most,l[k]); }
            if (most-least<6.f/255) { // no edge to follow: bilinear is indistinguishable and ten times cheaper
                for (unsigned c=0;c<3;c++) { float u=(float)p[F][c]*(1-px)+(float)p[G][c]*px,v=(float)p[J][c]*(1-px)+(float)p[K][c]*px; o[c]=(uint8_t)(u*(1-py)+v*py+.5f); }
                o[3]=255;
                continue;
            }
            Edge e={0,0,0};
            direction(&e,(1-px)*(1-py),l[B],l[E],l[F],l[G],l[J]);
            direction(&e,px*(1-py),l[C],l[F],l[G],l[H],l[K]);
            direction(&e,(1-px)*py,l[F],l[I],l[J],l[K],l[N]);
            direction(&e,px*py,l[G],l[J],l[K],l[L],l[O]);
            float r=e.x*e.x+e.y*e.y;
            if (r<1.f/32768) { r=1; e.x=1; } else r=rcp(sqrtf(r));
            e.x*=r; e.y*=r;
            float length=e.length*.5f; length*=length;
            float stretch=(e.x*e.x+e.y*e.y)*rcp(fmaxf(fabsf(e.x),fabsf(e.y)));
            float ax=1+(stretch-1)*length,ay=1-.5f*length,lobe=.5f+(.21f-.5f)*length,clip=rcp(lobe);
            float color[3]={0,0,0},total=0;
            for (unsigned k=0;k<12;k++) {
                float dx=(float)tap[k][0]-px,dy=(float)tap[k][1]-py;
                float vx=(dx*e.x+dy*e.y)*ax,vy=(-dx*e.y+dy*e.x)*ay,d=vx*vx+vy*vy;
                if (d>clip) d=clip;
                float wb=.4f*d-1,wa=lobe*d-1;
                wb*=wb; wa*=wa; wb=1.5625f*wb-.5625f;
                float v=wb*wa;
                color[0]+=(float)p[k][0]*v; color[1]+=(float)p[k][1]*v; color[2]+=(float)p[k][2]*v; total+=v;
            }
            float q=rcp(total);
            for (unsigned c=0;c<3;c++) { // no ringing beyond the four nearest texels
                float a=p[F][c],b=p[G][c],d=p[J][c],f=p[K][c];
                float low=fminf(fminf(a,b),fminf(d,f)),high=fmaxf(fmaxf(a,b),fmaxf(d,f)),v=color[c]*q;
                v=v<low?low:v>high?high:v;
                o[c]=(uint8_t)(v+.5f);
            }
            o[3]=255;
        }
    }
}
static void sharpen(void *user,unsigned band) {
    const Job *j=user;
    unsigned from=j->h*band/(unsigned)j->bands,to=j->h*(band+1)/(unsigned)j->bands;
    for (unsigned y=from;y<to;y++) {
        uint8_t *o=j->out+(size_t)y*j->stride;
        for (unsigned x=0;x<j->w;x++,o+=4) {
            const uint8_t *b=at(j,(int)x,(int)y-1),*d=at(j,(int)x-1,(int)y),*e=at(j,(int)x,(int)y),*f=at(j,(int)x+1,(int)y),*h=at(j,(int)x,(int)y+1);
            float lobe=-1e9f;
            for (unsigned c=0;c<3;c++) {
                float low=fminf(fminf(b[c],d[c]),fminf(f[c],h[c]))/255,high=fmaxf(fmaxf(b[c],d[c]),fmaxf(f[c],h[c]))/255,v=(float)e[c]/255;
                float hit_low=fminf(low,v)/(4*high+1e-6f),hit_high=(1-fmaxf(high,v))/(4*low-4-1e-6f);
                lobe=fmaxf(lobe,fmaxf(-hit_low,hit_high));
            }
            lobe=fmaxf(-(.25f-1.f/16),fminf(lobe,0))*j->sharp;
            float q=rcp(4*lobe+1);
            for (unsigned c=0;c<3;c++) { float v=(lobe*(float)(b[c]+d[c]+f[c]+h[c])+(float)e[c])*q; o[c]=(uint8_t)(v<=0?0:v>=254.5f?255:v+.5f); }
            o[3]=255;
        }
    }
}
int upscale_image(uint8_t *out,size_t stride,unsigned width,unsigned height,const uint8_t *in,size_t pitch,unsigned w,unsigned h,int guest,unsigned sharpness) {
    static uint8_t *rgba,*middle; static size_t rgba_size,middle_size;
    size_t need=(size_t)w*h*4,full=(size_t)width*height*4;
    if (!w || !h || !width || !height) return 0;
    if (guest) {
        if (rgba_size<need) { free(rgba); rgba=malloc(need); rgba_size=rgba?need:0; if (!rgba) return 0; }
        scale_image(rgba,(size_t)w*4,w,h,in,pitch,w,h,1,0);
        in=rgba; pitch=(size_t)w*4;
    }
    Job j={.in=in,.pitch=pitch,.w=w,.h=h,.out=out,.stride=stride,.width=width,.height=height,.sharp=(float)(sharpness>100?100:sharpness)/100,.bands=16};
    if (sharpness) {
        if (middle_size<full) { free(middle); middle=malloc(full); middle_size=middle?full:0; if (!middle) return 0; }
        if (w!=width || h!=height) { j.out=middle; j.stride=(size_t)width*4; platform_parallel(enlarge,&j,16); j.in=middle; j.pitch=j.stride; j.w=width; j.h=height; j.out=out; j.stride=stride; }
        platform_parallel(sharpen,&j,16);
    } else platform_parallel(enlarge,&j,16);
    return 1;
}
