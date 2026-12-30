// SPDX-License-Identifier: MIT
// PPU Benchmark: integer, floating point, VMX, memory, branches and calls. Speed is in the run report.
#include <altivec.h>
#include "guest.h"
static u32 table[4096] ALIGN(128),copy[4096] ALIGN(128); static float samples[4096] ALIGN(128);
static u32 crc(u32 rounds) { u32 c=~0u; for (u32 r=0;r<rounds;r++) for (u32 i=0;i<4096;i++) { c^=table[i]; for (u32 k=0;k<4;k++) c=c>>1^(0xedb88320u&-(c&1)); } return c; }
static u32 sieve(u32 rounds) { u32 n=0; for (u32 r=0;r<rounds;r++) { u8 *p=(u8*)copy; for (u32 i=0;i<16384;i++) p[i]=1; n=0; for (u32 i=2;i<16384;i++) if (p[i]) { ++n; for (u32 k=i+i;k<16384;k+=i) p[k]=0; } } return n; }
static double mandel(void) { double s=0; for (u32 y=0;y<96;y++) for (u32 x=0;x<128;x++) { double a=(double)(s32)x/48-2,b=(double)(s32)y/40-1.2,u=0,v=0; u32 i=0; while (i<48 && u*u+v*v<4) { double w=u*u-v*v+a; v=2*u*v+b; u=w; ++i; } s+=i; } return s; }
static u32 vectors(u32 rounds) { vector float k=vec_splats(1.0009765625f),b=vec_splats(.25f); vector unsigned int s=vec_splats(0u); for (u32 r=0;r<rounds;r++) for (u32 i=0;i<4096;i+=8) { vector float x=vec_ld(0,samples+i),y=vec_ld(16,samples+i); x=vec_madd(x,k,b); y=vec_madd(y,k,b); vec_st(x,0,samples+i); vec_st(y,16,samples+i); s=vec_add(s,vec_xor((vector unsigned int)x,vec_sl((vector unsigned int)y,vec_splat_u32(3)))); } u32 o[4] ALIGN(16); vec_st(s,0,o); return o[0]+o[1]+o[2]+o[3]; }
static u32 __attribute__((noinline)) fib(u32 n) { return n<2?n:fib(n-1)+fib(n-2); }
int main(void) {
    u32 seed=1; for (u32 i=0;i<4096;i++) { table[i]=seed=seed*1103515245u+12345u; samples[i]=(float)(s32)(i%97); }
    u32 a=crc(120),b=sieve(60),c=(u32)mandel(),d=vectors(1500),e=fib(27);
    CHECK(b==1900 && e==196418);
    _sys_printf("BENCH crc=%08x primes=%d mandel=%d vmx=%08x fib=%d",(int)a,(int)b,(int)c,(int)d,(int)e);
    return 42;
}
