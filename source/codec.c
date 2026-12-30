// SPDX-License-Identifier: MIT
#include "codec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef PS3NX2_FFMPEG
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#endif

// H.264 headers (ITU-T H.264, 7.3 and 8.2.1)
typedef struct { const uint8_t *p; size_t n,at; unsigned zeros,bit; uint8_t now; } Bits; // skips emulation prevention bytes
static unsigned bit(Bits *b) {
    if (!b->bit) {
        if (b->at<b->n && b->zeros>=2 && b->p[b->at]==3) { b->at++; b->zeros=0; }
        b->now=b->at<b->n?b->p[b->at++]:0; b->zeros=b->now?0:b->zeros+1; b->bit=8;
    }
    return b->now>>--b->bit&1;
}
static uint32_t bits(Bits *b,unsigned n) { uint32_t v=0; while (n--) v=v<<1|bit(b); return v; }
static uint32_t ue(Bits *b) { unsigned n=0; while (n<32 && !bit(b)) if (b->at>=b->n && !b->bit) return 0; else n++; return n>31?0:(1u<<n)-1+bits(b,n); }
static int32_t se(Bits *b) { uint32_t v=ue(b); return v&1?(int32_t)(v/2+1):-(int32_t)(v/2); }
static void hrd(Bits *b) { unsigned n=ue(b)+1; bits(b,8); for (unsigned i=0;i<n && i<32;i++) { ue(b); ue(b); bit(b); } bits(b,20); }
static void sequence_set(H264Headers *h,Bits *b) {
    CodecPicture *s=&h->stream;
    unsigned profile=bits(b,8); bits(b,16); ue(b);
    h->separate=0;
    if (profile==100 || profile==110 || profile==122 || profile==244 || profile==44 || profile==83 || profile==86 || profile==118 || profile==128) {
        unsigned chroma=ue(b);
        if (chroma==3) h->separate=(int)bit(b);
        ue(b); ue(b); bit(b);
        if (bit(b)) for (unsigned i=0;i<(chroma==3?12u:8u);i++) if (bit(b)) { int last=8,next=8; for (int j=0;j<(i<6?16:64);j++) { if (next) next=(last+se(b)+256)%256; if (next) last=next; } }
    }
    h->log2_frame=(int)ue(b)+4; h->order_type=(int)ue(b);
    if (!h->order_type) h->log2_order=(int)ue(b)+4;
    else if (h->order_type==1) { bit(b); se(b); se(b); unsigned n=ue(b); for (unsigned i=0;i<n && i<256;i++) se(b); }
    ue(b); bit(b); ue(b); ue(b);
    h->frame_only=s->frame_mbs_only=(uint8_t)bit(b);
    if (!h->frame_only) bit(b);
    bit(b);
    if (bit(b)) { ue(b); ue(b); ue(b); ue(b); }
    s->vui=(uint8_t)bit(b); s->sar=0; s->signal=s->colour=s->timing=s->fixed_rate=s->low_delay=s->full_range=0; s->video_format=5; s->primaries=s->transfer=s->matrix=2; s->sar_width=s->sar_height=0; s->rate_code=0;
    if (s->vui) {
        if (bit(b)) { s->sar=(uint8_t)bits(b,8); if (s->sar==255) { s->sar_width=(uint16_t)bits(b,16); s->sar_height=(uint16_t)bits(b,16); } }
        if (bit(b)) bit(b);
        if ((s->signal=(uint8_t)bit(b))) {
            s->video_format=(uint8_t)bits(b,3); s->full_range=(uint8_t)bit(b);
            if ((s->colour=(uint8_t)bit(b))) { s->primaries=(uint8_t)bits(b,8); s->transfer=(uint8_t)bits(b,8); s->matrix=(uint8_t)bits(b,8); }
        }
        if (bit(b)) { ue(b); ue(b); }
        if ((s->timing=(uint8_t)bit(b))) {
            uint32_t units=bits(b,32),scale=bits(b,32); s->fixed_rate=(uint8_t)bit(b);
            static const uint32_t rate[8]={23976,24000,25000,29970,30000,50000,59940,60000};
            if (units) { double v=1000.*scale/units/2; for (uint8_t i=0;i<8;i++) if (v>rate[i]-20 && v<rate[i]+20) s->rate_code=i; }
        }
        int a=(int)bit(b); if (a) hrd(b);
        int c=(int)bit(b); if (c) hrd(b);
        if (a || c) s->low_delay=(uint8_t)bit(b);
    }
    h->have=1;
}
int h264_headers(H264Headers *h,const uint8_t *d,size_t n,CodecPicture *out) {
    int found=0;
    for (size_t i=0;i+3<n && !found;i++) {
        if (d[i] || d[i+1] || d[i+2]!=1) continue;
        size_t end=i+4; while (end+2<n && !(d[end]==0 && d[end+1]==0 && d[end+2]<=1)) end++;
        if (end+2>=n) end=n;
        unsigned type=d[i+3]&31,ref=d[i+3]>>5&3;
        Bits b={d+i+4,end-i-4,0,0,0,0};
        if (type==7) sequence_set(h,&b);
        else if (type==8) { unsigned id=ue(&b)&255; ue(&b); h->picture_set[id].cabac=(uint8_t)bit(&b); h->picture_set[id].bottom=(uint8_t)bit(&b); h->picture_set[id].have=1; }
        else if ((type==1 || type==5) && h->have) {
            ue(&b); unsigned slice=ue(&b)%5,id=ue(&b)&255;
            if (h->separate) bits(&b,2);
            unsigned frame=bits(&b,(unsigned)h->log2_frame),field=0,bottom=0;
            if (!h->frame_only && (field=bit(&b))) bottom=bit(&b);
            if (type==5) ue(&b);
            int top=0,low=0;
            if (!h->order_type) {
                int lsb=(int)bits(&b,(unsigned)h->log2_order),max=1<<h->log2_order,delta=h->picture_set[id].bottom && !field?se(&b):0;
                if (type==5) h->previous_msb=h->previous_lsb=0;
                int msb=lsb<h->previous_lsb && h->previous_lsb-lsb>=max/2?h->previous_msb+max:lsb>h->previous_lsb && lsb-h->previous_lsb>max/2?h->previous_msb-max:h->previous_msb;
                top=msb+lsb; low=top+delta;
                if (ref) { h->previous_msb=msb; h->previous_lsb=lsb; }
            } else if (h->order_type==2) top=low=2*(int)frame-!ref;
            *out=h->stream;
            out->idr=type==5; out->type=slice==2 || slice==4?0:slice==1?2:1; out->cabac=h->picture_set[id].cabac;
            out->structure=field?bottom?2:1:top<=low?h->frame_only?0:3:4;
            out->order[0]=(int16_t)top; out->order[1]=(int16_t)low;
            out->progressive=(uint8_t)!field;
            found=1;
        }
        i=end-1;
    }
    return found;
}

size_t codec_picture_size(const CodecFrame *f,int format) {
    size_t n=(size_t)f->width*f->height;
    return format==PICTURE_YUV420?n+2*((size_t)((f->width+1)/2)*((f->height+1)/2)):format==PICTURE_UYVY?2*n:4*n;
}
static uint8_t clip(int v) { return v<0?0:v>255?255:(uint8_t)v; }
void codec_picture(const CodecFrame *f,int format,int bt709,uint8_t alpha,uint8_t *out) {
#ifdef PS3NX2_FFMPEG
    const AVFrame *a=f->native;
    unsigned w=f->width,h=f->height,cw=(w+1)/2,ch=(h+1)/2;
    // Interlaced 4:2:0 chroma belongs to its own field.
    int fields=(a->flags&AV_FRAME_FLAG_INTERLACED)!=0;
    if (format==PICTURE_YUV420) {
        for (unsigned y=0;y<h;y++,out+=w) memcpy(out,a->data[0]+(ptrdiff_t)y*a->linesize[0],w);
        for (unsigned p=1;p<3;p++) for (unsigned y=0;y<ch;y++,out+=cw) memcpy(out,a->data[p]+(ptrdiff_t)y*a->linesize[p],cw);
        return;
    }
    // 16.16 fixed point, limited range input
    const int rv=bt709?117504:104597,gu=bt709?-13954:-25675,gv=bt709?-34903:-53279,bu=bt709?138453:132201;
    int full=f->picture.full_range,scale=full?65536:76309,base=full?0:16;
    for (unsigned y=0;y<h;y++) {
        unsigned c=fields?((y&~3u)>>1)+(y&1):y/2;
        if (c>=ch) c=ch-1;
        const uint8_t *l=a->data[0]+(ptrdiff_t)y*a->linesize[0],*u=a->data[1]+(ptrdiff_t)c*a->linesize[1],*v=a->data[2]+(ptrdiff_t)c*a->linesize[2];
        if (format==PICTURE_UYVY) { for (unsigned x=0;x+1<w;x+=2,out+=4) { out[0]=u[x/2]; out[1]=l[x]; out[2]=v[x/2]; out[3]=l[x+1]; } if (w&1) { out[0]=u[w/2]; out[1]=l[w-1]; out+=2; } continue; }
        unsigned r=format==PICTURE_ARGB;
        for (unsigned x=0;x<w;x++,out+=4) {
            int Y=(l[x]-base)*scale+32768,U=u[x/2]-128,V=v[x/2]-128;
            out[r]=clip((Y+rv*V)>>16); out[r+1]=clip((Y+gu*U+gv*V)>>16); out[r+2]=clip((Y+bu*U)>>16); out[r?0:3]=alpha;
        }
    }
#else
    (void)f; (void)format; (void)bt709; (void)alpha; (void)out; (void)clip;
#endif
}
void codec_free(CodecFrame *f) {
    while (f) {
        CodecFrame *next=f->next;
#ifdef PS3NX2_FFMPEG
        if (f->native) { AVFrame *a=f->native; av_frame_free(&a); }
#endif
        free(f->sound); free(f); f=next;
    }
}
#ifdef PS3NX2_FFMPEG
struct Codec { CodecKind kind; AVCodecContext *context; AVPacket *packet; AVFrame *frame; H264Headers *headers; struct { uint64_t tag; CodecPicture picture; } unit[64]; unsigned units; uint8_t *copy; size_t room; };
static const enum AVCodecID ids[]={AV_CODEC_ID_NONE,AV_CODEC_ID_H264,AV_CODEC_ID_MPEG2VIDEO,AV_CODEC_ID_MP3,AV_CODEC_ID_ATRAC3,AV_CODEC_ID_ATRAC3P,AV_CODEC_ID_AAC,AV_CODEC_ID_AC3};
int codec_available(CodecKind k) { return k>CODEC_NONE && k<=CODEC_AC3 && avcodec_find_decoder(ids[k])!=NULL; }
const char *codec_library(void) { static char name[48]; unsigned v=avcodec_version(); snprintf(name,sizeof name,"FFmpeg libavcodec %u.%u.%u",v>>16,v>>8&255,v&255); return name; }
void codec_close(Codec *c) {
    if (!c) return;
    avcodec_free_context(&c->context); av_packet_free(&c->packet); av_frame_free(&c->frame); free(c->headers); free(c->copy); free(c);
}
Codec *codec_open(CodecKind kind,const CodecSetup *p) {
    if (!codec_available(kind)) return NULL;
    Codec *c=calloc(1,sizeof *c);
    const AVCodec *codec=avcodec_find_decoder(ids[kind]);
    av_log_set_level(AV_LOG_QUIET);
    if (!c) return NULL;
    c->kind=kind; c->context=avcodec_alloc_context3(codec); c->packet=av_packet_alloc(); c->frame=av_frame_alloc();
    if (kind==CODEC_H264) c->headers=calloc(1,sizeof *c->headers);
    if (!c->context || !c->packet || !c->frame || (kind==CODEC_H264 && !c->headers)) { codec_close(c); return NULL; }
    AVCodecContext *x=c->context;
    x->flags|=AV_CODEC_FLAG_COPY_OPAQUE;
    x->thread_count=1;
    if (p && kind>=CODEC_MP3) {
        x->sample_rate=p->rate; if (p->channels) av_channel_layout_default(&x->ch_layout,p->channels);
        x->block_align=p->block;
        uint8_t extra[14]; unsigned n=0;
        if (kind==CODEC_ATRAC3) { // the header of a WAV file with this stream
            unsigned samples=1024u*(unsigned)p->channels;
            const uint8_t e[14]={1,0,(uint8_t)samples,(uint8_t)(samples>>8),0,0,(uint8_t)(p->joint!=0),0,(uint8_t)(p->joint!=0),0,1,0,0,0}; memcpy(extra,e,14); n=14;
        } else if (kind==CODEC_AAC && p->raw) { unsigned v=(unsigned)(p->profile+1)<<11|(unsigned)(p->rate_index&15)<<7|(unsigned)(p->channels&15)<<3; extra[0]=(uint8_t)(v>>8); extra[1]=(uint8_t)v; n=2; }
        if (n && (x->extradata=av_mallocz(n+AV_INPUT_BUFFER_PADDING_SIZE))) { memcpy(x->extradata,extra,n); x->extradata_size=(int)n; }
    }
    if (avcodec_open2(x,codec,NULL)<0) { codec_close(c); return NULL; }
    return c;
}
static CodecFrame *take(Codec *c) {
    AVFrame *a=c->frame;
    CodecFrame *f=calloc(1,sizeof *f);
    if (!f) return NULL;
    size_t unit=(size_t)a->opaque;
    f->tag=c->unit[unit%64].tag;
    if (c->kind<=CODEC_MPEG2) {
        f->width=(unsigned)a->width; f->height=(unsigned)a->height; f->picture=c->unit[unit%64].picture;
        if (a->format!=AV_PIX_FMT_YUV420P && a->format!=AV_PIX_FMT_YUVJ420P) { free(f); return NULL; }
        f->picture.full_range|=a->format==AV_PIX_FMT_YUVJ420P;
        if (c->kind==CODEC_MPEG2) {
            CodecPicture *p=&f->picture;
            p->type=a->pict_type==AV_PICTURE_TYPE_I?1:a->pict_type==AV_PICTURE_TYPE_P?2:3; p->primaries=(uint8_t)a->color_primaries; p->transfer=(uint8_t)a->color_trc; p->matrix=(uint8_t)a->colorspace;
            p->progressive=!(a->flags&AV_FRAME_FLAG_INTERLACED); p->top_first=(a->flags&AV_FRAME_FLAG_TOP_FIELD_FIRST)!=0; p->repeat_first=a->repeat_pict!=0;
            p->sar_width=(uint16_t)a->sample_aspect_ratio.num; p->sar_height=(uint16_t)a->sample_aspect_ratio.den;
            double dar=a->sample_aspect_ratio.den && a->sample_aspect_ratio.num?(double)a->width*a->sample_aspect_ratio.num/a->height/a->sample_aspect_ratio.den:0;
            p->aspect=a->sample_aspect_ratio.num==a->sample_aspect_ratio.den?1:dar>2?4:dar>1.5?3:2;
            AVRational r=c->context->framerate; static const uint32_t rate[8]={23976,24000,25000,29970,30000,50000,59940,60000};
            if (r.den) { double v=1000.*r.num/r.den; for (uint8_t i=0;i<8;i++) if (v>rate[i]-20 && v<rate[i]+20) p->rate_code=i; }
        }
        f->native=av_frame_clone(a);
        if (!f->native) { free(f); return NULL; }
        return f;
    }
    unsigned n=(unsigned)a->nb_samples,ch=(unsigned)a->ch_layout.nb_channels;
    f->samples=n; f->channels=ch; f->rate=(unsigned)a->sample_rate;
    if (!(f->sound=malloc((size_t)n*ch*sizeof(float)+1))) { free(f); return NULL; }
    for (unsigned k=0;k<ch;k++) for (unsigned i=0;i<n;i++) {
        float v=0;
        switch (a->format) {
        case AV_SAMPLE_FMT_FLTP: v=((const float*)(const void*)a->extended_data[k])[i]; break;
        case AV_SAMPLE_FMT_FLT: v=((const float*)(const void*)a->data[0])[i*ch+k]; break;
        case AV_SAMPLE_FMT_S16P: v=((const int16_t*)(const void*)a->extended_data[k])[i]/32768.f; break;
        case AV_SAMPLE_FMT_S16: v=((const int16_t*)(const void*)a->data[0])[i*ch+k]/32768.f; break;
        }
        f->sound[i*ch+k]=v;
    }
    return f;
}
CodecFrame *codec_decode(Codec *c,const uint8_t *data,size_t bytes,uint64_t tag,int *failed) {
    CodecFrame *first=NULL,**last=&first;
    AVPacket *p=c->packet;
    av_packet_unref(p);
    if (bytes) { // FFmpeg reads a little past the end
        if (bytes+AV_INPUT_BUFFER_PADDING_SIZE>c->room) { free(c->copy); c->room=bytes+AV_INPUT_BUFFER_PADDING_SIZE; c->copy=malloc(c->room); if (!c->copy) { c->room=0; ++*failed; return NULL; } }
        memcpy(c->copy,data,bytes); memset(c->copy+bytes,0,AV_INPUT_BUFFER_PADDING_SIZE);
        unsigned n=c->units++;
        c->unit[n%64].tag=tag; memset(&c->unit[n%64].picture,0,sizeof(CodecPicture));
        if (c->headers) h264_headers(c->headers,data,bytes,&c->unit[n%64].picture);
        p->data=c->copy; p->size=(int)bytes; p->opaque=(void*)(size_t)n;
    }
    int rc=avcodec_send_packet(c->context,bytes?p:NULL);
    if (rc<0 && rc!=AVERROR_EOF) ++*failed;
    while (avcodec_receive_frame(c->context,c->frame)>=0) {
        CodecFrame *f=take(c);
        av_frame_unref(c->frame);
        if (f) { *last=f; last=&f->next; } else ++*failed;
    }
    if (!bytes) avcodec_flush_buffers(c->context);
    p->data=NULL; p->size=0;
    return first;
}
#else
int codec_available(CodecKind k) { (void)k; return 0; }
const char *codec_library(void) { return "none"; }
Codec *codec_open(CodecKind k,const CodecSetup *p) { (void)k; (void)p; return NULL; }
void codec_close(Codec *c) { (void)c; }
CodecFrame *codec_decode(Codec *c,const uint8_t *d,size_t n,uint64_t t,int *failed) { (void)c; (void)d; (void)n; (void)t; ++*failed; return NULL; }
#endif
