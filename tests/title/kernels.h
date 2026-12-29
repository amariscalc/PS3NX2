// SPDX-License-Identifier: MIT
// Endian-neutral workloads. Compiled for the guest and for the host, whose
// result is the reference value.
#pragma once
#include <stdint.h>
static uint64_t mix(uint64_t h,uint64_t v) { h^=v; h*=0x100000001b3ull; return h^(h>>29); }
static uint32_t lcg(uint32_t *s) { return *s=*s*1664525u+1013904223u; }
static uint64_t kernel_crc(void) {
    static uint32_t table[256];
    static uint8_t data[20000];
    uint32_t seed=7,crc=~0u;
    for (uint32_t i=0;i<256;i++) { uint32_t c=i; for (int k=0;k<8;k++) c=c&1?0xedb88320u^(c>>1):c>>1; table[i]=c; }
    for (unsigned i=0;i<sizeof data;i++) data[i]=(uint8_t)(lcg(&seed)>>24);
    for (unsigned i=0;i<sizeof data;i++) crc=table[(crc^data[i])&255]^(crc>>8);
    return crc;
}
static void sort(int64_t *v,int lo,int hi) {
    while (lo<hi) {
        int64_t p=v[(lo+hi)/2]; int i=lo,j=hi;
        while (i<=j) { while (v[i]<p) i++; while (v[j]>p) j--; if (i<=j) { int64_t t=v[i]; v[i++]=v[j]; v[j--]=t; } }
        if (j-lo<hi-i) { sort(v,lo,j); lo=i; } else { sort(v,i,hi); hi=j; }
    }
}
static uint64_t kernel_sort(void) {
    static int64_t v[4000];
    uint32_t seed=99; uint64_t h=1;
    for (int i=0;i<4000;i++) v[i]=(int64_t)((uint64_t)lcg(&seed)<<32|lcg(&seed))>>(i%40);
    sort(v,0,3999);
    for (int i=0;i<4000;i++) h=mix(h,(uint64_t)v[i]);
    return h;
}
static uint64_t kernel_double(void) {
    static double a[24][24],b[24][24]; uint64_t h=3;
    for (int i=0;i<24;i++) for (int j=0;j<24;j++) { a[i][j]=1.0/(i+j+1); b[i][j]=(i*7-j*3)*0.125+1e-3*j; }
    for (int i=0;i<24;i++) for (int j=0;j<24;j++) {
        double s=0; for (int k=0;k<24;k++) s=s+a[i][k]*b[k][j];
        double q=s/(1+i)-j; float f=(float)q; int64_t n=(int64_t)(q*4096); int32_t m=(int32_t)(f*64);
        union { double d; uint64_t u; } x={q}; h=mix(mix(mix(h,x.u),(uint64_t)n),(uint64_t)(int64_t)m);
    }
    return h;
}
static uint64_t bits(uint64_t v) { uint64_t n=0; for (;v;v&=v-1) n++; return n; }
static uint64_t kernel_integer(void) {
    uint32_t seed=5; uint64_t h=9;
    for (int i=0;i<3000;i++) {
        uint64_t a=(uint64_t)lcg(&seed)<<32|lcg(&seed),b=((uint64_t)lcg(&seed)<<(i&15))|1;
        int32_t c=(int32_t)lcg(&seed),d=(int32_t)(lcg(&seed)|1);
        h=mix(h,a/b); h=mix(h,a%b); h=mix(h,(uint64_t)((int64_t)a/(int64_t)(b|3)));
        if (d!=-1) h=mix(h,(uint64_t)(int64_t)(c/d)+(uint64_t)(int64_t)(c%d));
        h=mix(h,(a>>(i&63))|(b<<(63-(i&63)))); h=mix(h,(uint64_t)__builtin_clzll(b)+bits(a));
        h=mix(h,(uint64_t)((__uint128_t)a*b>>64)); h=mix(h,a+b<a);
        h=mix(h,__builtin_bswap64(a)^__builtin_bswap32((uint32_t)b));
        h=mix(h,(uint64_t)((int64_t)a>>(i&31))); h=mix(h,(uint32_t)c<<(i&31)|(uint32_t)c>>((32-(i&31))&31));
    }
    return h;
}
#ifdef __ALTIVEC__
#include <altivec.h>
static void vector_blend(float *out,const float *a,const float *b,int n) {
    for (int i=0;i<n;i+=4) {
        // Misaligned load through lvsl and vperm, then a fused multiply-add.
        vector float lo=vec_ld(0,a+i),hi=vec_ld(15,a+i),x=vec_perm(lo,hi,vec_lvsl(0,a+i));
        vec_st(vec_madd(x,vec_ld(0,b+i),vec_splats(0.5f)),0,out+i);
    }
}
#else
#include <math.h>
static void vector_blend(float *out,const float *a,const float *b,int n) { for (int i=0;i<n;i++) out[i]=fmaf(a[i],b[i],0.5f); }
#endif
static uint64_t kernel_vector(void) {
    static float a[261] __attribute__((aligned(16))),b[256] __attribute__((aligned(16))),o[256] __attribute__((aligned(16)));
    uint64_t h=11;
    for (int i=0;i<261;i++) a[i]=(float)(i*3-200)*0.0625f;
    for (int i=0;i<256;i++) b[i]=1.0f/(float)(i+2);
    for (int k=0;k<4;k++) { vector_blend(o,a+k,b,256); for (int i=0;i<256;i++) { union { float f; uint32_t u; } x={o[i]}; h=mix(h,x.u); } }
    return h;
}
static uint64_t kernels(void) {
    return mix(mix(mix(mix(kernel_crc(),kernel_sort()),kernel_double()),kernel_integer()),kernel_vector());
}
