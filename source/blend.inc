// SPDX-License-Identifier: MIT
// Additive blend equation with independent RGB and alpha factors.
static int valid_factor(unsigned f) {
    return f==0 || f==1 || (f>=0x300 && f<=0x307);
}
static unsigned factor(unsigned f,const uint8_t *src,const uint8_t *dst,unsigned k) {
    if (f<2) return f*255;
    unsigned v=f<0x302?src[k]:f<0x304?src[0]:f<0x306?dst[0]:dst[k];
    return f&1?255-v:v;
}
static void write_color(const Geometry *g,uint8_t *dst,const uint8_t *src) {
    // Alpha last: RGB factors may reference the original destination alpha.
    for (unsigned j=1;j<=4;j++) {
        unsigned k=j%4;
        if (!(g->mask&(1u<<(24-8*k)))) continue;
        unsigned value=src[k];
        if (g->blend) {
            unsigned shift=k?0:16;
            unsigned a=factor((g->sf>>shift)&65535,src,dst,k);
            unsigned b=factor((g->df>>shift)&65535,src,dst,k);
            value=(a*value+b*dst[k]+127)/255;
        }
        dst[k]=(uint8_t)(value>255?255:value);
    }
}
