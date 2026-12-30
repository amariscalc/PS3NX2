// SPDX-License-Identifier: MIT
// PPUOPT: kernels that stress what a recompiler has to get right. Each runs cold and hot and must give the same,
// known result: calls, tables, carries, conditions, rotates, vectors, aliased stores, doubles.
#include "guest.h"
static u32 seed; static u32 rnd(void) { return seed=seed*1664525u+1013904223u; }
static u32 mix(u32 h,u32 v) { return (h<<5|h>>27)^v*0x9e3779b1u; }
// Calls: through a table of functions, recursive and with many live registers
typedef u32 (*Step)(u32,u32);
static __attribute__((noinline)) u32 s0(u32 a,u32 b) { return a+b; } static __attribute__((noinline)) u32 s1(u32 a,u32 b) { return a^(b<<3); } static __attribute__((noinline)) u32 s2(u32 a,u32 b) { return a-(b>>2); }
static __attribute__((noinline)) u32 ack(u32 m,u32 n) { return !m?n+1:!n?ack(m-1,1):ack(m-1,ack(m,n-1)); }
static __attribute__((noinline)) u32 calls(void) { static Step volatile table[4]={s0,s1,s2,s0}; u32 h=1; for (u32 i=0;i<6000;i++) h=table[(h>>7^i)&3](h,i)+(h>>31); return h^ack(2,9); }
static __attribute__((noinline)) u32 states(void) { // a dense switch: indirect jumps that change target
    u32 s=0,a=1,h=0; seed=5;
    for (u32 i=0;i<12000;i++) { u32 r=rnd()>>13; switch ((s+r)%11) { case 0: a+=r; s=3; break; case 1: a^=r<<2; s=7; break; case 2: a=-a; s=1; break; case 3: a*=3; s=9; break; case 4: a>>=1; s=0; break; case 5: a|=r; s=5; break; case 6: a&=~r; s=2; break; case 7: a+=a<<4; s=10; break; case 8: a-=r; s=4; break; case 9: a=a<<9|a>>23; s=6; break; default: h=mix(h,a); s=8; } }
    return h^a;
}
static __attribute__((noinline)) u32 carries(void) { // 256 bit multiply and add, 64x64 to 128
    u64 x[4]={0x123456789abcdef1ull,0xfedcba9876543217ull,0x0f1e2d3c4b5a6978ull,0xffffffffffffffc5ull},y[4]={~0ull,1,0x8000000000000000ull,0x5555555555555555ull},z[4]={0}; u32 h=0;
    for (u32 r=0;r<400;r++) {
        unsigned __int128 c=0;
        for (u32 i=0;i<4;i++) { c+=(unsigned __int128)x[i]*y[r&3]+z[i]; z[i]=(u64)c; c>>=64; }
        u64 k=(u64)c; for (u32 i=0;i<4;i++) { u64 s=x[i]-k; k=s>x[i]; x[i]=s; }
        y[r&3]=z[(r+1)&3]|1; h=mix(h,(u32)z[r&3]^(u32)(x[3]>>32));
    }
    return h;
}
static __attribute__((noinline)) u32 sha(void) { // rotates and logic; the digest of "abc" is known
    u32 w[80]={0x61626380}; for (u32 i=1;i<16;i++) w[i]=0; w[15]=24; u32 q[5]={0x67452301,0xefcdab89,0x98badcfe,0x10325476,0xc3d2e1f0}; u32 all=0;
    #define R(v,n) ((v)<<(n)|(v)>>(32-(n)))
    for (u32 again=0;again<30;again++) {
        for (u32 i=16;i<80;i++) w[i]=R(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
        u32 a=q[0],b=q[1],c=q[2],d=q[3],e=q[4];
        for (u32 i=0;i<80;i++) { u32 f=i<20?(b&c)|(~b&d):i<40?b^c^d:i<60?(b&c)|(b&d)|(c&d):b^c^d,k=i<20?0x5a827999:i<40?0x6ed9eba1:i<60?0x8f1bbcdc:0xca62c1d6,t=R(a,5)+f+e+k+w[i]; e=d; d=c; c=R(b,30); b=a; a=t; }
        q[0]+=a; q[1]+=b; q[2]+=c; q[3]+=d; q[4]+=e; if (!again && q[0]!=0xa9993e36u) return 0; all=mix(all,q[4]);
    }
    return all;
}
static u32 list[2048]; static __attribute__((noinline)) void quick(s32 l,s32 r) { while (l<r) { u32 p=list[(l+r)/2]; s32 i=l,j=r; while (i<=j) { while (list[i]<p) ++i; while (list[j]>p) --j; if (i<=j) { u32 t=list[i]; list[i++]=list[j]; list[j--]=t; } } if (j-l<r-i) { quick(l,j); l=i; } else { quick(i,r); r=j; } } }
static __attribute__((noinline)) u32 sorting(void) { u32 sum=0,h=0; seed=77; for (u32 i=0;i<2048;i++) sum+=list[i]=rnd(); quick(0,2047); for (u32 i=0;i<2048;i++) { if (i && list[i-1]>list[i]) return 0; sum-=list[i]; h=mix(h,list[i]); } return sum?0:h; }
static __attribute__((noinline)) u32 aliases(void) { // loads that must see the store just before, in every width
    static union { u8 b[64]; u16 h[32]; u32 w[16]; u64 d[8]; float f[16]; } volatile m; u32 h=0; for (u32 i=0;i<8;i++) m.d[i]=0;
    for (u32 i=0;i<5000;i++) { m.w[i&15]+=i; m.b[(i*7)&63]^=(u8)i; m.h[(i*3)&31]+=m.b[(i+1)&63]; m.d[i&7]=m.d[(i+3)&7]+m.w[(i*5)&15]; if (!(i&31)) { m.f[i>>5&15]=(float)(i>>5); h=mix(h,m.w[i>>5&15]); } h+=m.h[(i*11)&31]; }
    return h;
}
typedef u8 V16 __attribute__((vector_size(16))); typedef u32 V4 __attribute__((vector_size(16))); typedef float F4 __attribute__((vector_size(16)));
static __attribute__((noinline)) u32 vectors(void) {
    static u32 t[256] ALIGN(16); seed=9; for (u32 i=0;i<256;i++) t[i]=rnd(); V4 a={1,2,3,4},b={5,6,7,8}; F4 f={1,2,3,4},g={.5f,.25f,.125f,.0625f}; const V16 turn={5,4,7,6,1,0,3,2,13,12,15,14,9,8,11,10};
    for (u32 r=0;r<40;r++) for (u32 i=0;i<64;i++) { V4 v=*(V4*)(t+4*i); a=a+(v^b); b=(V4)__builtin_shuffle((V16)a,(V16)v,turn); b=(b<<3)|(b>>29); v=(V4)(a>b); *(V4*)(t+4*i)=(a&v)|(b&~v); f=f*g+(F4){1,1,1,1}; if (!(i&7)) f=f-(F4){.5f,.5f,.5f,.5f}; }
    u32 h=a[0]^b[1]^a[2]^b[3]; for (u32 i=0;i<256;i++) h=mix(h,t[i]); for (u32 i=0;i<4;i++) h=mix(h,(u32)(s32)(f[i]*65536)); return h;
}
static __attribute__((noinline)) u32 doubles(void) { double x=.5,y=0,h=0; for (u32 i=1;i<4000;i++) { x=x*3.7*(1-x); y+=x/(double)i; if (x>y*.25) h+=x*x; else h-=y; float n=(float)h; h+=(double)n*0x1p-30; } return (u32)(s32)(h*1024)^(u32)(s32)(y*1048576); }
static __attribute__((noinline)) u32 bytes(void) { static char text[600]; u32 h=0; for (u32 i=0;i<599;i++) text[i]=(char)('a'+(i*i+3*i)%26); for (u32 r=0;r<12;r++) { char *p=text,*e=p; while (*e) ++e; --e; while (p<e) { char t=*p; *p++=*e; *e--=t; } for (p=text;*p;p++) h=h*31+(u32)(*p&0x5f)+(u32)(*p>'m'); } return h; }
int main(void) {
    static u32 (*const kernel[])(void)={calls,states,carries,sha,sorting,aliases,vectors,doubles,bytes}; static const char *const names[]={"calls","states","carries","sha1","sort","aliases","vectors","doubles","bytes"};
    static const u32 known[]={0x0077e4a6,0x19781bd0,0x6d25c71f,0x3fbfeb0f,0xe434de48,0x18e12f05,0x0556f619,0xfed3c52e,0x2b172bc0}; u32 all=0,bad=0;
    for (u32 k=0;k<9;k++) {
        u32 first=kernel[k](),us=0; u64 start=sys_time_get_system_time();
        for (u32 i=0;i<20;i++) { u32 v=kernel[k](); if (v!=first) { _sys_printf("%s: %08x became %08x in run %d\n",names[k],first,v,(int)i+2); return 1; } }
        us=(u32)(sys_time_get_system_time()-start)/20; all=mix(all,first);
        if (first!=known[k]) { ++bad; _sys_printf("0x%08x, // %s\n",first,names[k]); }
        else _sys_printf("%s %d us, ",names[k],(int)us);
    }
    if (bad) return 2;
    _sys_printf("PPUOPT 9 kernels, 21 runs each, hash %08x",all);
    return 42;
}
