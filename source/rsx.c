// SPDX-License-Identifier: MIT
// FIFO, method dispatch, vertex fetch, semaphores and 2D transfers.
#include "rsx.h"
#include "platform.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define R(m) (s->reg[(m)>>2])
float rsx_f(uint32_t v) { float f; memcpy(&f,&v,4); return f; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static void put32(uint8_t *p,uint32_t v) { p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }

RsxStatus rsx_unsupported(Rsx *s,const char *what,const uint32_t w[4]) {
    if (!s->error[0]) {
        snprintf(s->error,sizeof s->error,"%s",what);
        if (w) memcpy(s->error_words,w,16);
    }
    return RSX_UNSUPPORTED;
}
uint32_t rsx_io_address(const Rsx *s,uint32_t offset) {
    unsigned page=offset>>20;
    if (page>=RSX_IO_PAGES || !s->io[page]) return 0;
    return (uint32_t)(s->io[page]-1)<<20|(offset&0xfffff);
}
uint8_t *rsx_at(Rsx *s,unsigned location,uint32_t offset,size_t n) {
    if (location==RSX_LOCAL) return s->vram && offset<=s->vram_size && n<=s->vram_size-offset?s->vram+offset:NULL;
    uint32_t at=rsx_io_address(s,offset);
    if (!at || !n) return at?guest_map_at(s->map,at,1):NULL;
    for (size_t k=(1u<<20)-(offset&0xfffff);k<n;k+=1u<<20) // the span must also be contiguous in the I/O map
        if (rsx_io_address(s,offset+(uint32_t)k)!=at+k) return NULL;
    return guest_map_at(s->map,at,n);
}
void rsx_stored(Rsx *s,unsigned location,uint32_t offset,size_t n) {
    if (location==RSX_MAIN && s->cpu) ppu_dirty(s->cpu,rsx_io_address(s,offset),n);
    if (s->backend->stored) s->backend->stored(s,location,offset,n);
}
static void reset(Rsx *s) {
    // Values that libgcm establishes when it creates a context.
    static const uint32_t values[][2]={{0x208,8|2<<5|1<<8},{0x220,1},{0x308,0x207},{0x314,0x00010001},{0x318,0},{0x320,0x80068006},{0x324,0x01010101},
        {0x32c,255},{0x330,0x207},{0x338,255},{0x33c,0x1e00},{0x340,0x1e00},{0x344,0x1e00},{0x34c,255},{0x350,0x207},{0x358,255},{0x35c,0x1e00},{0x360,0x1e00},{0x364,0x1e00},
        {0x368,0x1d01},{0x370,0},{0x398,0x3f800000},{0x8c0,4096u<<16},{0x8c4,4096u<<16},{0xa6c,0x201},{0xa70,1},{0x1828,0x1b02},{0x182c,0x1b02},{0x1830,0x405},{0x1834,0x901},
        {0x1ee0,0x3f800000},{0x1e94,2},{0x1ff0,0xffff},{0x1ff4,0xffffffff},{0x1e98,1u<<24}};
    memset(s->reg,0,sizeof s->reg);
    memset(s->touched,0,sizeof s->touched);
    for (unsigned i=0;i<sizeof values/sizeof *values;i++) R(values[i][0])=values[i][1];
    for (unsigned i=0;i<16;i++) { s->current[i][0]=s->current[i][1]=s->current[i][2]=0; s->current[i][3]=1; }
    for (unsigned k=0;k<16;k++) R(0x1a10+32*k)=0xaae4;
    s->vertex_dirty=1;
}
Rsx *rsx_create(void) {
    Rsx *s=calloc(1,sizeof *s);
    if (!s) return NULL;
    s->vertex=calloc(1,sizeof *s->vertex);
    s->fragment=calloc(1,sizeof *s->fragment);
    s->backend=&rsx_software;
    if (!s->vertex || !s->fragment) { rsx_destroy(s); return NULL; }
    reset(s);
    return s;
}
void rsx_destroy(Rsx *s) {
    if (!s) return;
    if (s->backend && s->backend->destroy) s->backend->destroy(s);
    platform_parallel_stop();
    free(s->vertex); free(s->fragment); free(s->batch); free(s->restarts); free(s->inline_words); free(s);
}

// Programs are decoded when their microcode changes.
int rsx_program(Rsx *s) {
    if (s->vertex_dirty) {
        unsigned start=R(0x1ea0)&511;
        ++s->counters.vertex_compiles;
        if (!rsx_decode_vertex(s->vertex,s->transform,RSX_VP_MAX*4,start)) { rsx_unsupported(s,s->vertex->error,s->vertex->error_word); return 0; }
        s->vertex_dirty=0;
    }
    uint32_t v=R(0x8e4),offset=v&~3u;
    unsigned location=(v&3)==1?RSX_LOCAL:RSX_MAIN;
    static uint32_t words[RSX_FP_MAX*8];
    // Length first: follow the instructions up to the end bit.
    unsigned n=0;
    for (;;) {
        const uint8_t *p=(v&3) && n+4<=RSX_FP_MAX*8?rsx_at(s,location,offset+4*n,16):NULL;
        if (!p) { rsx_unsupported(s,"fragment program address",NULL); return 0; }
        for (unsigned i=0;i<4;i++) words[n+i]=be32(p+4*i);
        uint32_t first=words[n]<<16|words[n]>>16,flow=words[n+2]&0x8000;
        n+=4;
        // An inline constant follows any instruction that reads one.
        int constant=0;
        for (unsigned i=1;i<4 && !flow;i++) constant|=((words[n-4+i]>>16)&3)==2;
        if (constant) {
            const uint8_t *q=n+4<=RSX_FP_MAX*8?rsx_at(s,location,offset+4*n,16):NULL;
            if (!q) { rsx_unsupported(s,"fragment program address",NULL); return 0; }
            for (unsigned i=0;i<4;i++) words[n+i]=be32(q+4*i);
            n+=4;
        }
        if (first&1) break;
    }
    uint64_t h=UINT64_C(14695981039346656037);
    for (unsigned i=0;i<n;i++) h=(h^words[i])*UINT64_C(1099511628211);
    h^=h>>29;
    if (s->fragment->count && s->fragment->hash==h && s->fragment->bytes==4*n) return 1;
    ++s->counters.fragment_compiles;
    if (!rsx_decode_fragment(s->fragment,words,n)) { s->fragment->count=0; rsx_unsupported(s,s->fragment->error,s->fragment->error_word); return 0; }
    return 1;
}

// Vertex data
static int grow(void **list,unsigned *capacity,unsigned need,size_t item) {
    if (need<=*capacity) return 1;
    unsigned n=*capacity?*capacity:64;
    while (n<need) n*=2;
    void *p=realloc(*list,n*item);
    if (!p) return 0;
    *list=p; *capacity=n;
    return 1;
}
static void decode_attribute(const uint8_t *p,unsigned type,unsigned n,float out[4]) {
    out[0]=out[1]=out[2]=0; out[3]=1;
    if (type==6) {
        uint32_t v=be32(p);
        out[0]=(float)(int16_t)(v<<5)/32767.f; out[1]=(float)(int16_t)(v>>11<<5)/32767.f; out[2]=(float)(int16_t)(v>>22<<6)/32767.f;
        return;
    }
    for (unsigned i=0;i<n;i++) switch (type) {
    case 1: out[i]=(float)(int16_t)(p[2*i]<<8|p[2*i+1])/32767.f; break;
    case 2: out[i]=rsx_f(be32(p+4*i)); break;
    case 3: out[i]=rsx_unhalf((uint16_t)(p[2*i]<<8|p[2*i+1])); break;
    case 4: out[i]=(float)p[i]/255.f; break;
    case 5: out[i]=(float)(int16_t)(p[2*i]<<8|p[2*i+1]); break;
    case 7: case 0: out[i]=p[i]; break;
    }
}
static unsigned attribute_bytes(unsigned type,unsigned n) { return type==6?4:n*(type==2?4:type==4 || type==7 || !type?1:2); }
static RsxStatus fetch(Rsx *s,uint32_t index,float out[16][4]) {
    for (unsigned k=0;k<16;k++) {
        uint32_t format=R(0x1740+4*k),where=R(0x1680+4*k);
        unsigned type=format&15,n=(format>>4)&15,stride=(format>>8)&255,divider=format>>16;
        if (!n) { memcpy(out[k],s->current[k],16); continue; }
        if (n>4 || type>7) return rsx_unsupported(s,"vertex attribute format",NULL);
        uint32_t at=index;
        if (divider>1) at=R(0x1fc0)>>k&1?index%divider:index/divider;
        uint64_t offset=(uint64_t)at*stride+(where&0x7fffffff)+R(0x1738);
        const uint8_t *p=offset>>32?NULL:rsx_at(s,where>>31,(uint32_t)offset,attribute_bytes(type,n));
        if (!p) return RSX_FAULT;
        decode_attribute(p,type,n,out[k]);
    }
    return RSX_OK;
}
static RsxStatus append(Rsx *s,uint32_t index) {
    if (s->batch_count>=RSX_BATCH) return RSX_LIMIT;
    if (!grow((void**)&s->batch,&s->batch_capacity,s->batch_count+1,sizeof *s->batch)) return RSX_LIMIT;
    RsxStatus rc=fetch(s,index,s->batch[s->batch_count]);
    if (rc) return rc;
    ++s->batch_count;
    ++s->counters.vertices;
    return RSX_OK;
}
static RsxStatus restart(Rsx *s) {
    if (!grow((void**)&s->restarts,&s->restart_capacity,s->restart_count+1,sizeof *s->restarts)) return RSX_LIMIT;
    s->restarts[s->restart_count++]=s->batch_count;
    return RSX_OK;
}
static RsxStatus indexed(Rsx *s,uint32_t index) {
    ++s->counters.indices;
    if (R(0x1dac) && index==R(0x1db0)) return restart(s);
    return append(s,(index+R(0x173c))&0xffffffff);
}
static RsxStatus draw_range(Rsx *s,uint32_t range,int elements) {
    uint32_t first=range&0xffffff,count=(range>>24)+1;
    if (!R(0x1808)) return rsx_unsupported(s,"draw outside BEGIN and END",NULL);
    for (uint32_t i=0;i<count;i++) {
        RsxStatus rc;
        if (elements) {
            uint32_t dma=R(0x1820),size=dma&16?2:4;
            uint64_t at=(uint64_t)R(0x181c)+(uint64_t)(first+i)*size;
            const uint8_t *p=at>>32?NULL:rsx_at(s,dma&1,(uint32_t)at,size);
            if (!p) return RSX_FAULT;
            rc=indexed(s,size==2?(uint32_t)p[0]<<8|p[1]:be32(p));
        } else rc=append(s,first+i+R(0x173c));
        if (rc) return rc;
    }
    return RSX_OK;
}
static RsxStatus inline_array(Rsx *s) { // vertices packed in the command stream
    unsigned stride=0,words=s->inline_count;
    s->inline_count=0;
    for (unsigned k=0;k<16;k++) { unsigned f=R(0x1740+4*k); if (f>>4&15) stride+=(attribute_bytes(f&15,f>>4&15)+3)&~3u; }
    if (!stride) return rsx_unsupported(s,"inline array without attributes",NULL);
    const uint8_t *p=(const uint8_t*)s->inline_words;
    for (size_t at=0;at+stride<=4*(size_t)words;at+=stride) {
        if (s->batch_count>=RSX_BATCH || !grow((void**)&s->batch,&s->batch_capacity,s->batch_count+1,sizeof *s->batch)) return RSX_LIMIT;
        const uint8_t *q=p+at;
        for (unsigned k=0;k<16;k++) {
            unsigned f=R(0x1740+4*k),n=f>>4&15,type=f&15;
            if (!n) { memcpy(s->batch[s->batch_count][k],s->current[k],16); continue; }
            if (n>4 || type>7) return rsx_unsupported(s,"vertex attribute format",NULL);
            decode_attribute(q,type,n,s->batch[s->batch_count][k]);
            q+=(attribute_bytes(type,n)+3)&~3u;
        }
        ++s->batch_count; ++s->counters.vertices;
    }
    return RSX_OK;
}
// Before a title sets a surface its clip area is empty and nothing can be drawn.
static int no_surface(const Rsx *s) { return !(R(0x200)>>16) || !(R(0x204)>>16); }
static RsxStatus begin_end(Rsx *s,uint32_t value,uint32_t before) {
    static const uint32_t none[4];
    if (value) {
        if (before || value>10) return rsx_unsupported(s,"primitive type or nested BEGIN",none);
        s->batch_count=s->restart_count=s->inline_count=0;
        return RSX_OK;
    }
    if (!before) return RSX_OK; // END without BEGIN has no effect
    RsxStatus rc=s->inline_count?inline_array(s):RSX_OK;
    if (rc || !s->batch_count) return rc;
    unsigned enabled=R(0x1e98)>>24;
    if (enabled==2) { // conditional rendering on a report
        uint32_t at=s->label+0x1400+(R(0x1e98)&0xffffff);
        const uint8_t *r=guest_map_at(s->map,at,16);
        if (r && !be32(r+8)) return RSX_OK;
    }
    if (no_surface(s)) return RSX_OK;
    if (!rsx_program(s)) return RSX_UNSUPPORTED;
    ++s->counters.draws;
    RsxDraw d={before,s->batch_count,(const float (*)[16][4])s->batch,s->restarts,s->restart_count};
    return s->backend->draw(s,&d);
}

// 2D engines
static RsxStatus copy_rows(Rsx *s,unsigned from,uint32_t in,int32_t in_pitch,unsigned to,uint32_t out,int32_t out_pitch,uint32_t length,uint32_t lines) {
    if (!length || !lines) return RSX_OK;
    ++s->counters.transfers; s->counters.transfer_bytes+=(uint64_t)length*lines;
    for (uint32_t y=0;y<lines;y++) {
        uint32_t a=in+(uint32_t)((int64_t)y*in_pitch),b=out+(uint32_t)((int64_t)y*out_pitch);
        const uint8_t *p=rsx_at(s,from,a,length);
        uint8_t *q=rsx_at(s,to,b,length);
        if (!p || !q) return RSX_FAULT;
        memmove(q,p,length);
        rsx_stored(s,to,b,length);
    }
    return RSX_OK;
}
static unsigned dma_location(uint32_t handle) { return handle==0xfeed0001u; }
static RsxStatus scaled_image(Rsx *s) { // NV3089 onto an NV3062 or NV309E surface
    if (s->backend->sync) s->backend->sync(s);
    uint32_t surface=R(0xc198),format=R(0xc300),clip=R(0xc308),clip_size=R(0xc30c),point=R(0xc310),size=R(0xc314);
    uint32_t in_size=R(0xc400),in_format=R(0xc404),in_offset=R(0xc408),in_point=R(0xc40c);
    int swizzled=surface==0x31337a73;
    unsigned in_bytes=format==0xa || format==0xb || format==7?2:4,out_bytes,out_location,out_pitch=0,log_w=0,log_h=0;
    uint32_t out_offset,out_format;
    if (format==1 || format==2) in_bytes=2; // A1R5G5B5, X1R5G5B5
    if (swizzled) {
        uint32_t f=R(0x8300);
        out_format=f&0xffff; log_w=(f>>16)&255; log_h=f>>24; out_offset=R(0x8304); out_location=dma_location(R(0x8184));
    } else { out_format=R(0x6300); out_pitch=R(0x6304)>>16; out_offset=R(0x630c); out_location=dma_location(R(0x6188)); }
    if (out_format==4) out_bytes=2; else if (out_format==0xa) out_bytes=4; else if (out_format==0xb) out_bytes=4; else if (out_format==1) out_bytes=1;
    else return rsx_unsupported(s,"image transfer destination format",(uint32_t[]){out_format,format,surface,0});
    if (out_bytes==1) in_bytes=1;
    if (in_bytes!=out_bytes) return rsx_unsupported(s,"image transfer with format conversion",(uint32_t[]){out_format,format,surface,0});
    int32_t dsdx=(int32_t)R(0xc318),dtdy=(int32_t)R(0xc31c);
    unsigned in_w=in_size&65535,in_h=in_size>>16,in_pitch=in_format&65535,filter=in_format>>24;
    unsigned x0=clip&65535,y0=clip>>16,w=clip_size&65535,h=clip_size>>16,px=point&65535,py=point>>16,ow=size&65535,oh=size>>16;
    unsigned from=dma_location(R(0xc184));
    if (!in_w || !in_h || !ow || !oh || !w || !h) return RSX_OK;
    ++s->counters.transfers;
    uint32_t left=px>x0?px:x0,top=py>y0?py:y0,right=px+ow<x0+w?px+ow:x0+w,bottom=py+oh<y0+h?py+oh:y0+h;
    int64_t su=(int64_t)(in_point&65535)<<16,sv=(int64_t)(in_point>>16)<<16; // 12.4 fixed point to 20.
    int linear=filter==1 && out_bytes==4 && (dsdx!=1<<20 || dtdy!=1<<20);
    for (uint32_t y=top;y<bottom;y++) for (uint32_t x=left;x<right;x++) {
        int64_t u=su+(int64_t)(x-px)*dsdx,v=sv+(int64_t)(y-py)*dtdy;
        int64_t ix=u>>20,iy=v>>20;
        if (ix<0) ix=0;
        if (iy<0) iy=0;
        if (ix>=in_w) ix=in_w-1;
        if (iy>=in_h) iy=in_h-1;
        const uint8_t *p=rsx_at(s,from,in_offset+(uint32_t)iy*in_pitch+(uint32_t)ix*in_bytes,in_bytes);
        uint32_t at=out_offset+(swizzled?rsx_morton(x,y,1u<<log_w,1u<<log_h)*out_bytes:y*out_pitch+x*out_bytes);
        uint8_t *q=rsx_at(s,out_location,at,out_bytes);
        if (!p || !q) return RSX_FAULT;
        if (linear) {
            int64_t jx=ix+1<in_w?ix+1:ix,jy=iy+1<in_h?iy+1:iy;
            const uint8_t *a=rsx_at(s,from,in_offset+(uint32_t)iy*in_pitch+(uint32_t)jx*4,4),*b=rsx_at(s,from,in_offset+(uint32_t)jy*in_pitch+(uint32_t)ix*4,4),
                *c=rsx_at(s,from,in_offset+(uint32_t)jy*in_pitch+(uint32_t)jx*4,4);
            if (!a || !b || !c) return RSX_FAULT;
            unsigned fx=(unsigned)(u>>12)&255,fy=(unsigned)(v>>12)&255;
            for (unsigned k=0;k<4;k++) q[k]=(uint8_t)((p[k]*(256-fx)*(256-fy)+a[k]*fx*(256-fy)+b[k]*(256-fx)*fy+c[k]*fx*fy+32768)>>16);
        } else memcpy(q,p,out_bytes);
    }
    if (right>left && bottom>top) {
        if (swizzled) rsx_stored(s,out_location,out_offset,(size_t)out_bytes<<(log_w+log_h));
        else rsx_stored(s,out_location,out_offset+top*out_pitch+left*out_bytes,(size_t)(bottom-top-1)*out_pitch+(right-left)*out_bytes);
    }
    s->counters.transfer_bytes+=(uint64_t)(right>left?right-left:0)*(bottom>top?bottom-top:0)*out_bytes;
    return RSX_OK;
}

// Labels, reports and semaphores
static uint8_t *dma_word(Rsx *s,uint32_t handle,uint32_t offset,size_t n,uint32_t *address) {
    uint32_t at=0;
    switch (handle) {
    case 0x66606660: case 0x66616661: at=offset<0x1000?s->label+offset:0; break;
    case 0x66626660: at=offset<0x8000?s->label+0x1400+offset:0; break;
    case 0xbad68000: at=rsx_io_address(s,0x0e000000+offset); break;
    case 0xfeed0001: at=rsx_io_address(s,offset); break;
    case 0xfeed0000: *address=0; return rsx_at(s,RSX_LOCAL,offset,n);
    case 0: at=s->label+offset; break; // never configured: libgcm default
    }
    *address=at;
    return at?guest_map_at(s->map,at,n):NULL;
}
static void order(Rsx *s,int samples) { if (s->backend->order) s->backend->order(s,samples); else if (s->backend->sync) s->backend->sync(s); }
static RsxStatus release(Rsx *s,uint32_t handle,uint32_t offset,uint32_t value) {
    uint32_t at;
    uint8_t *p=dma_word(s,handle,offset,4,&at);
    if (!p) return RSX_FAULT;
    order(s,0);
    put32(p,value);
    if (at && s->cpu) ppu_dirty(s->cpu,at,4);
    ++s->counters.semaphores;
    return RSX_OK;
}
static RsxStatus report(Rsx *s,uint32_t arg) {
    uint32_t at,type=arg>>24;
    uint8_t *p=dma_word(s,R(0x1a8)?R(0x1a8):0x66626660,arg&0xffffff,16,&at);
    if (!p) return RSX_FAULT;
    order(s,type==1);
    uint64_t t=s->timestamp?s->timestamp(s->user):s->counters.methods;
    put32(p,(uint32_t)(t>>32)); put32(p+4,(uint32_t)t); put32(p+8,type==1?s->counters.zpass:0); put32(p+12,0);
    if (at && s->cpu) ppu_dirty(s->cpu,at,16);
    return RSX_OK;
}

static int in_range(uint32_t m,uint32_t a,uint32_t n) { return m>=a && m<a+n; }
// Methods that only hold state, by class.
static int known(uint32_t m) {
    static const uint16_t r[][2]={{0x0,4},{0x50,4},{0x60,16},{0x100,8},{0x110,4},{0x140,4},{0x180,0x3c},{0x200,0x34},{0x238,8},{0x280,16},{0x2b8,0x48},{0x300,0x8c},{0x394,8},
        {0x3b0,20},{0x8c0,8},{0x8cc,12},{0x8e4,4},{0x900,0x80},{0xa00,8},{0xa0c,4},{0xa1c,4},{0xa20,0x20},{0xa60,0x20},{0xa80,0x80},{0xb00,0x80},{0xb80,0x80},{0x1428,8},{0x1438,4},{0x1450,8},
        {0x145c,4},{0x1478,8},{0x1480,0x80},{0x1500,0x100},{0x1680,0x40},{0x1710,12},{0x1738,8},{0x1740,0x40},{0x17c8,8},{0x1800,0x80},{0x1880,0x140},{0x1a00,0x200},{0x1c00,0x100},{0x1d00,0x40},
        {0x1d60,8},{0x1d6c,0x34},{0x1da0,8},{0x1dac,16},{0x1e40,0x40},{0x1e94,0x1c},{0x1ee0,12},{0x1ef8,8},{0x1f00,0x80},{0x1fc0,0x1c},{0x1fe0,4},{0x1fe8,0x14},
        {0x2000,4},{0x2180,12},{0x230c,32},{0x6000,4},{0x6180,12},{0x6300,16},{0x8000,4},{0x8180,8},{0x8300,8},{0xa000,4},{0xa180,32},{0xa2f8,24},{0xa400,0x1c00},
        {0xc000,4},{0xc180,28},{0xc2fc,36},{0xc400,16}};
    for (unsigned i=0;i<sizeof r/sizeof *r;i++) if (in_range(m,r[i][0],r[i][1])) return 1;
    return m>=0xe000; // driver commands
}
static void attribute(Rsx *s,unsigned index,unsigned component,float v) { s->current[index&15][component]=v; }
RsxStatus rsx_method(Rsx *s,uint32_t m,uint32_t v) {
    uint32_t before=R(m);
    if (!known(m)) { ++s->counters.unknown; return rsx_unsupported(s,"unknown RSX method",(uint32_t[]){m,v,0,0}); }
    R(m)=v;
    s->touched[m>>2]=1;
    if (in_range(m,0x1f00,0x80)) { // transform constants, 32 vectors at most per load
        unsigned at=s->constant_at+(m-0x1f00)/4;
        if (at<2048) { s->constant[at/4].v[at%4]=rsx_f(v); }
        return RSX_OK;
    }
    if (in_range(m,0xb80,0x80)) {
        if (s->transform_at<RSX_VP_MAX*4) { if (s->transform[s->transform_at]!=v) { s->transform[s->transform_at]=v; s->vertex_dirty=1; } ++s->transform_at; }
        return RSX_OK;
    }
    if (in_range(m,0x1c00,0x100)) {
        unsigned k=(m-0x1c00)/16;
        attribute(s,k,(m>>2)&3,rsx_f(v));
        if (R(0x1808) && !k && (m&15)==12) { ++s->immediate; return append(s,0); }
        return RSX_OK;
    }
    if (in_range(m,0x1500,0x100)) { unsigned k=(m-0x1500)/16; attribute(s,k,(m>>2)&3,rsx_f(v)); s->current[k][3]=1; if (R(0x1808) && !k && (m&15)==8) return append(s,0); return RSX_OK; }
    if (in_range(m,0x1880,0x80)) { unsigned k=(m-0x1880)/8; if (!(m&4)) { s->current[k][2]=0; s->current[k][3]=1; } attribute(s,k,(m>>2)&1,rsx_f(v)); if (R(0x1808) && !k && m&4) return append(s,0); return RSX_OK; }
    if (in_range(m,0x1e40,0x40)) { unsigned k=(m-0x1e40)/4; s->current[k][0]=rsx_f(v); s->current[k][1]=s->current[k][2]=0; s->current[k][3]=1; if (R(0x1808) && !k) return append(s,0); return RSX_OK; }
    if (in_range(m,0x1900,0x40)) { unsigned k=(m-0x1900)/4; s->current[k][0]=(float)(int16_t)v; s->current[k][1]=(float)(int16_t)(v>>16); s->current[k][2]=0; s->current[k][3]=1; if (R(0x1808) && !k) return append(s,0); return RSX_OK; }
    if (in_range(m,0x1940,0x40)) { unsigned k=(m-0x1940)/4; for (unsigned i=0;i<4;i++) s->current[k][i]=(float)(v>>(8*i)&255)/255.f; if (R(0x1808) && !k) return append(s,0); return RSX_OK; }
    if (in_range(m,0x1980,0x80) || in_range(m,0xa80,0x80)) {
        int scaled=m<0x1000; unsigned base=scaled?0xa80:0x1980,k=(m-base)/8,i=(m>>2&1)*2;
        for (unsigned j=0;j<2;j++) { float f=(float)(int16_t)(v>>(16*j)); s->current[k][i+j]=scaled?f/32767.f:f; }
        if (R(0x1808) && !k && i) return append(s,0);
        return RSX_OK;
    }
    if (m>=0xa400 && m<0xc000) { // NV308A: pixels from the command stream
        unsigned format=R(0xa300),bytes=R(0x6300)==4?2:4,at=(m-0xa400)/4,x=R(0xa304)&65535,y=R(0xa304)>>16;
        (void)format;
        uint32_t offset=R(0x630c)+y*(R(0x6304)>>16)+x*bytes+4*at;
        if (4*at>=(R(0xa308)&65535)*bytes) return RSX_OK;
        uint8_t *p=rsx_at(s,dma_location(R(0x6188)),offset,4);
        if (!p) return RSX_FAULT;
        if (bytes==2) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; if (4*at+4<=(R(0xa308)&65535)*2) { p[2]=(uint8_t)(v>>24); p[3]=(uint8_t)(v>>16); } }
        else put32(p,v);
        rsx_stored(s,dma_location(R(0x6188)),offset,4);
        // Programs patched through the FIFO must be decoded again; their hash covers that.
        return RSX_OK;
    }
    switch (m) {
    case 0x50: s->ref=v; return RSX_OK;
    case 0x68: { // semaphore acquire
        uint32_t at;
        const uint8_t *p=dma_word(s,R(0x60),R(0x64),4,&at);
        if (!p) return RSX_FAULT;
        if (be32(p)!=v) return RSX_WAIT;
        ++s->counters.semaphores;
        return RSX_OK;
    }
    case 0x6c: return release(s,R(0x60),R(0x64),v);
    case 0x110: order(s,0); return RSX_OK;
    case 0x1d70: return release(s,R(0x1a4),R(0x1d6c),(v&0xff00ff00)|(v&0xff)<<16|(v>>16&0xff));
    case 0x1d74: return release(s,R(0x1a4),R(0x1d6c),v);
    case 0x1d94: { ++s->counters.clears; return no_surface(s)?RSX_OK:s->backend->clear(s,v); }
    case 0x1808: return begin_end(s,v,before);
    case 0x1814: return draw_range(s,v,0);
    case 0x1824: return draw_range(s,v,1);
    case 0x180c: { RsxStatus rc=indexed(s,v&65535); return rc?rc:indexed(s,v>>16); }
    case 0x1810: return indexed(s,v);
    case 0x1818:
        if (!grow((void**)&s->inline_words,&s->inline_capacity,s->inline_count+1,4)) return RSX_LIMIT;
        put32((uint8_t*)(s->inline_words+s->inline_count++),v);
        return RSX_OK;
    case 0x1e9c: s->transform_at=(v&511)*4; return RSX_OK;
    case 0x1ea0: if (before!=v) s->vertex_dirty=1; return RSX_OK;
    case 0x1efc: s->constant_at=(v&511)*4; return RSX_OK;
    case 0x1800: return report(s,v);
    case 0x17c8: if (v==1) s->counters.zpass=0; return RSX_OK;
    case 0x2328: {
        if (s->backend->sync) s->backend->sync(s);
        uint32_t f=R(0x2324),in=f&255,out=f>>8&255,length=R(0x231c),lines=R(0x2320);
        unsigned from=dma_location(R(0x2184)),to=dma_location(R(0x2188));
        if (in==1 && out==1) return copy_rows(s,from,R(0x230c),(int32_t)R(0x2314),to,R(0x2310),(int32_t)R(0x2318),length,lines);
        if (!in || in>4 || !out || out>4) return rsx_unsupported(s,"memory transfer element size",(uint32_t[]){f,0,0,0});
        ++s->counters.transfers;
        for (uint32_t y=0;y<lines;y++) for (uint32_t x=0;x<length;x++) {
            uint32_t a=R(0x230c)+(uint32_t)((int64_t)y*(int32_t)R(0x2314))+x*in,b=R(0x2310)+(uint32_t)((int64_t)y*(int32_t)R(0x2318))+x*out;
            const uint8_t *p=rsx_at(s,from,a,1); uint8_t *q=rsx_at(s,to,b,1);
            if (!p || !q) return RSX_FAULT;
            *q=*p; rsx_stored(s,to,b,1);
        }
        return RSX_OK;
    }
    case 0xc40c: return scaled_image(s);
    case 0xeb00: s->user_argument=v; return RSX_USER;
    case 0xfeac: s->flip_buffer=v; return RSX_FLIP;
    }
    return RSX_OK;
}

RsxStatus rsx_run(Rsx *s,unsigned budget) {
    while (budget--) {
        if (s->get==s->put) return RSX_IDLE;
        uint32_t at=rsx_io_address(s,s->get);
        const uint8_t *p=at?guest_map_at(s->map,at,4):NULL;
        if (!p || s->get&3) return RSX_FAULT;
        uint32_t h=be32(p);
        ++s->counters.commands;
        if ((h&0xe0000003u)==0x20000000u) { s->get=h&0x1ffffffc; continue; }
        if ((h&3)==1) { s->get=h&0xfffffffc; continue; }
        if ((h&3)==2) {
            if (s->call) return rsx_unsupported(s,"nested FIFO call",(uint32_t[]){h,s->get,0,0});
            s->call=s->get+4; s->get=h&0xfffffffc; continue;
        }
        if ((h&0xffff0003u)==0x00020000u) {
            if (!s->call) return rsx_unsupported(s,"FIFO return without a call",(uint32_t[]){h,s->get,0,0});
            s->get=s->call; s->call=0; continue;
        }
        unsigned count=(h>>18)&2047;
        if (!count) { // padding between packets
            if (h&~0x4003fffcu) return rsx_unsupported(s,"malformed FIFO command",(uint32_t[]){h,s->get,0,0});
            s->get+=4; continue;
        }
        if (h&0xa0030003u) return rsx_unsupported(s,"malformed FIFO command",(uint32_t[]){h,s->get,0,0});
        if (s->put>s->get && s->put-s->get<4*(count+1)) return RSX_STARVED;
        uint32_t method=h&0xfffc,step=h&0x40000000u?0:4;
        for (unsigned i=s->resume;i<count;i++) {
            at=rsx_io_address(s,s->get+4+4*i);
            p=at?guest_map_at(s->map,at,4):NULL;
            if (!p) return RSX_FAULT;
            uint32_t m=(method+step*i)&0xfffc;
            s->counters.last_method=m;
            s->counters.last_value=be32(p);
            RsxStatus rc=rsx_method(s,m,s->counters.last_value);
            if (rc==RSX_WAIT) { s->resume=i; return rc; }
            if (rc && rc!=RSX_FLIP && rc!=RSX_USER) return rc;
            ++s->counters.methods;
            if (rc) { // consumed, and the owner reacts before the next method
                s->resume=i+1;
                if (s->resume==count) { s->resume=0; s->get+=4*(count+1); }
                return rc;
            }
        }
        s->resume=0;
        s->get+=4*(count+1);
    }
    return RSX_OK;
}
