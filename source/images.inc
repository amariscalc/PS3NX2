// SPDX-License-Identifier: GPL-2.0-only
// cellPngDec and cellJpgDec: whole pictures from files or memory. Structures follow
// RPCS3's headers. The title's allocation callbacks are not called, because the
// decoder keeps its state on the host; partial decoding is not provided.
enum { IMAGE_HEADER=1, IMAGE_FORMAT, IMAGE_ARG, IMAGE_SEQ, IMAGE_BUSY, IMAGE_FATAL, IMAGE_OPEN, PICTURES=16 };
typedef struct { int kind; uint8_t *data; size_t size; ImageInfo info; uint32_t mode,space,pack,fixed,alpha,bytes_per_line; int stage; } ImageStream; // kind: 1 decoder, 2 stream
static uint32_t image_fail(int jpg,unsigned e) { return (jpg?0x80611100u:0x80611200u)+e; }
static unsigned space_components(uint32_t space) { return space==1?1:space==2 || space==3?3:space==9?2:space==4?1:4; }
static PpuStatus picture_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    uint32_t id=(uint32_t)g[11],a=(uint32_t)g[3],b=(uint32_t)g[4],d=(uint32_t)g[5],e=(uint32_t)g[6];
    int jpg=id>=H_FIRST_CELLJPGDEC && id<=H_LAST_CELLJPGDEC;
    unsigned op=id-(jpg?H_FIRST_CELLJPGDEC:H_FIRST_CELLPNGDEC); // both lists have the same order
    enum { CREATE, EXT_CREATE, OPEN, READ_HEADER, SET_PARAMETER, DECODE, CLOSE, DESTROY };
    #define FAIL(n) return reply(c,image_fail(jpg,(n)))
    if (!s->images && !(s->images=calloc(PICTURES,sizeof(ImageStream)))) FAIL(IMAGE_FATAL);
    ImageStream *all=s->images,*p=NULL;
    if (op<=EXT_CREATE) {
        if (!pointer(c,a,4,4) || !b || !d) FAIL(IMAGE_ARG);
        unsigned i=0;
        while (i<PICTURES && all[i].kind) ++i;
        if (i==PICTURES) FAIL(IMAGE_FATAL);
        all[i].kind=1;
        ppu_write32(c,a,i+1); if (pointer(c,d,4,4)) ppu_write32(c,d,jpg?0x00200000u:0x00420000u);
        return reply(c,0);
    }
    if (!a || a>PICTURES || all[a-1].kind!=1) FAIL(IMAGE_ARG);
    if (op==DESTROY) { all[a-1].kind=0; return reply(c,0); }
    if (op==OPEN) { // decoder, stream*, source, open info
        if (!pointer(c,b,4,4) || !pointer(c,d,jpg?32:40,4) || !pointer(c,e,4,4)) FAIL(IMAGE_ARG);
        unsigned i=0;
        while (i<PICTURES && all[i].kind) ++i;
        if (i==PICTURES) FAIL(IMAGE_FATAL);
        p=all+i;
        uint32_t offset=get32(c,d+12),size=get32(c,d+16),memory=get32(c,d+20),bytes=get32(c,d+24);
        uint8_t *data=NULL; size_t n=0;
        if (get32(c,d)==1) {
            const uint8_t *from=bytes?ppu_at(c,memory,bytes):NULL;
            if (!from || !(data=malloc(bytes))) FAIL(IMAGE_ARG);
            memcpy(data,from,bytes); n=bytes;
        } else {
            char path[1024]; uint8_t *file; size_t length;
            take_text(c,get32(c,d+4),path,sizeof path);
            if (!vfs_load(&s->fs,path,&file,&length)) FAIL(IMAGE_OPEN);
            if (offset>length) { free(file); FAIL(IMAGE_OPEN); }
            n=length-offset; if (size && size<n) n=size;
            memmove(file,file+offset,n); data=file;
        }
        ImageInfo info;
        if (!image_info(data,n,&info) || info.png==jpg) { free(data); FAIL(IMAGE_HEADER); }
        *p=(ImageStream){.kind=2,.data=data,.size=n,.info=info};
        ppu_write32(c,b,i+1); ppu_write32(c,e,(uint32_t)n);
        return reply(c,0);
    }
    if (!b || b>PICTURES || all[b-1].kind!=2) FAIL(IMAGE_ARG);
    p=all+b-1;
    static const uint8_t png_space[]={1,0,2,4,9,0,10};
    switch (op) {
    case CLOSE: free(p->data); memset(p,0,sizeof *p); return reply(c,0);
    case READ_HEADER:
        if (!pointer(c,d,jpg?16:28,4)) FAIL(IMAGE_ARG);
        ppu_write32(c,d,p->info.width); ppu_write32(c,d+4,p->info.height); ppu_write32(c,d+8,p->info.channels);
        if (jpg) ppu_write32(c,d+12,p->info.channels==1?1:3); // grayscale or YCbCr
        else { ppu_write32(c,d+12,png_space[p->info.type<7?p->info.type:2]); ppu_write32(c,d+16,p->info.depth); ppu_write32(c,d+20,p->info.interlaced); ppu_write32(c,d+24,0); }
        if (!p->stage) p->stage=1;
        return reply(c,0);
    case SET_PARAMETER: {
        if (!p->stage) FAIL(IMAGE_SEQ);
        if (!pointer(c,d,jpg?24:28,4) || !pointer(c,e,jpg?40:40,8)) FAIL(IMAGE_ARG);
        uint32_t down=jpg?get32(c,d+4):1;
        p->mode=get32(c,d+(jpg?12:4)); p->space=get32(c,d+(jpg?16:8));
        if (jpg) { p->fixed=1; p->alpha=ts8(c,d+20); if (down!=1) FAIL(IMAGE_ARG); } // no reduced decoding
        else { uint32_t bits=get32(c,d+12); p->pack=get32(c,d+16); p->fixed=get32(c,d+20); p->alpha=get32(c,d+24)&255; if (bits!=8 || !p->pack) FAIL(IMAGE_ARG); }
        if (p->mode>1 || (p->space!=1 && p->space!=2 && p->space!=9 && p->space!=10 && p->space!=20)) FAIL(IMAGE_ARG);
        unsigned n=space_components(p->space);
        put64(c,e,(uint64_t)p->info.width*n); ppu_write32(c,e+8,p->info.width); ppu_write32(c,e+12,p->info.height); ppu_write32(c,e+16,n);
        if (jpg) { ppu_write32(c,e+20,p->mode); ppu_write32(c,e+24,p->space); ppu_write32(c,e+28,1); ppu_write32(c,e+32,0); }
        else { ppu_write32(c,e+20,8); ppu_write32(c,e+24,p->mode); ppu_write32(c,e+28,p->space); ppu_write32(c,e+32,0); }
        p->stage=2;
        return reply(c,0);
    }
    case DECODE: { // decoder, stream, data, control, output info
        if (p->stage!=2) FAIL(IMAGE_SEQ);
        uint32_t out=(uint32_t)g[7];
        if (!d || !pointer(c,e,8,8) || !pointer(c,out,jpg?12:16,4)) FAIL(IMAGE_ARG);
        unsigned n=space_components(p->space),w=p->info.width,h=p->info.height;
        uint64_t line=(uint64_t)get32(c,e)<<32|get32(c,e+4);
        if (line<(uint64_t)w*n || line*h>UINT32_MAX || !ppu_at(c,d,(size_t)line*(h-1)+w*n)) FAIL(IMAGE_ARG);
        unsigned rw,rh;
        uint8_t *rgba=image_decode(p->data,p->size,&rw,&rh);
        if (!rgba) FAIL(IMAGE_FORMAT);
        if (rw!=w || rh!=h) { image_free(rgba); FAIL(IMAGE_FORMAT); }
        for (unsigned y=0;y<h;y++) {
            const uint8_t *from=rgba+(size_t)y*w*4;
            uint8_t *to=ppu_at(c,d+(uint32_t)line*(p->mode?h-1-y:y),w*n);
            for (unsigned x=0;x<w;x++,from+=4,to+=n) {
                uint8_t alpha=p->fixed?(uint8_t)p->alpha:from[3];
                switch (p->space) {
                case 1: to[0]=from[0]; break;
                case 9: to[0]=from[0]; to[1]=alpha; break;
                case 2: memcpy(to,from,3); break;
                case 10: memcpy(to,from,3); to[3]=alpha; break;
                default: to[0]=alpha; memcpy(to+1,from,3);
                }
            }
        }
        ppu_dirty(c,d,(size_t)line*(h-1)+w*n);
        image_free(rgba);
        if (jpg) { ppu_write32(c,out,0); ppu_write32(c,out+4,h); ppu_write32(c,out+8,0); } else for (unsigned i=0;i<4;i++) ppu_write32(c,out+4*i,0); // finished
        ++s->report->images;
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
    #undef FAIL
}
static void images_release(Session *s) { ImageStream *p=s->images; for (unsigned i=0;p && i<PICTURES;i++) free(p[i].data); free(p); s->images=NULL; }
