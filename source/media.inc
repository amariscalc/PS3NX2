// SPDX-License-Identifier: GPL-2.0-only
// cellAdec and cellVdec. Access units are decoded on a host thread of their own; a hidden guest thread per decoder
// makes the title's callbacks in the order the console does: unit done, then each output, then sequence done.
// Structures and error numbers follow RPCS3's headers.
#include "codec.h"
enum { DECODERS=8, UNITS=4, OUTPUTS=16, MESSAGES=64, ITEMS=32, ITEM_BYTES=0x400, MEDIA_THREAD=0x1ffff00 };
enum { SAY_UNIT, SAY_OUTPUT, SAY_END, SAY_ERROR };
#define ADEC_ERROR 0x80610000u
#define VDEC_ERROR 0x80610100u
typedef struct { uint8_t *data; uint32_t size,address; uint64_t pts,dts,user; int end; } MediaUnit;
typedef struct { uint8_t say; uint32_t value; } MediaMessage;
typedef struct Decoder {
    unsigned id; int video,type,sequence; CodecKind kind; Codec *codec; CodecSetup setup;
    uint32_t opd,argument,memory,stack; int priority;
    uint32_t word; float scale; unsigned rate_code;
    MediaUnit unit[UNITS]; unsigned unit_head,unit_count; int busy;
    struct { uint64_t pts,dts,user; uint32_t address,size; } history[64]; unsigned units;
    CodecFrame *output[OUTPUTS]; unsigned out_head,out_count,items,item_ahead;
    MediaMessage message[MESSAGES]; unsigned say_head,say_count;
} Decoder;
typedef struct Media { HostLock lock; PlatformThread *thread; uint32_t quit; Session *session; Decoder decoder[DECODERS]; unsigned serial; uint64_t work_us; } Media;

static void media_say(Decoder *d,unsigned say,uint32_t value) { if (d->say_count<MESSAGES) d->message[(d->say_head+d->say_count++)%MESSAGES]=(MediaMessage){(uint8_t)say,value}; }
static CodecFrame *lpcm(const Decoder *d,const uint8_t *p,size_t n,uint64_t tag) { // big-endian samples
    unsigned bytes=d->word==16?2:d->word==0?4:3,ch=(unsigned)(d->setup.channels?d->setup.channels:2);
    CodecFrame *f=calloc(1,sizeof *f);
    if (!f) return NULL;
    f->tag=tag; f->channels=ch; f->rate=(unsigned)d->setup.rate; f->samples=(unsigned)(n/bytes/ch);
    if (!(f->sound=malloc((size_t)f->samples*ch*4+4))) { free(f); return NULL; }
    for (size_t i=0;i<(size_t)f->samples*ch;i++) { int32_t v=bytes==2?(int32_t)((uint32_t)p[2*i]<<24|(uint32_t)p[2*i+1]<<16):(int32_t)((uint32_t)p[3*i]<<24|(uint32_t)p[3*i+1]<<16|(uint32_t)p[3*i+2]<<8); f->sound[i]=(float)v/2147483648.f; }
    return f;
}
// Decodes the oldest unit of one decoder. Returns 0 when nothing can be done now.
static int media_step(Media *m) {
    host_lock(&m->lock,2);
    Decoder *d=NULL;
    for (unsigned i=0;i<DECODERS && !d;i++) { Decoder *x=m->decoder+i; if (x->id && x->unit_count && !x->busy && x->out_count+4<=OUTPUTS) d=x; }
    if (!d) { host_unlock(&m->lock); return 0; }
    MediaUnit u=d->unit[d->unit_head];
    d->busy=1;
    host_unlock(&m->lock);
    uint64_t from=platform_microseconds();
    int failed=0; CodecFrame *f=NULL;
    if (d->codec) f=codec_decode(d->codec,u.data,u.end?0:u.size,u.user,&failed);
    else if (!u.end) f=lpcm(d,u.data,u.size,u.user);
    host_lock(&m->lock,2);
    m->work_us+=platform_microseconds()-from;
    free(u.data);
    d->unit_head=(d->unit_head+1)%UNITS; d->unit_count--; d->busy=0;
    if (failed) media_say(d,SAY_ERROR,d->video?VDEC_ERROR+0x80:ADEC_ERROR+1);
    if (!u.end) media_say(d,SAY_UNIT,d->video?0:u.address);
    while (f) {
        CodecFrame *next=f->next; f->next=NULL;
        if (d->out_count<OUTPUTS) { d->output[(d->out_head+d->out_count++)%OUTPUTS]=f; media_say(d,SAY_OUTPUT,0); } else codec_free(f);
        f=next;
    }
    if (u.end) media_say(d,SAY_END,0);
    host_unlock(&m->lock);
    return 1;
}
static void media_work(void *user) { Media *m=user; while (!__atomic_load_n(&m->quit,__ATOMIC_ACQUIRE)) if (!media_step(m)) platform_sleep(200); }
static Media *media_open(Session *s) {
    if (s->media || !(s->media=calloc(1,sizeof *s->media))) return s->media;
    s->media->session=s;
    if (s->clock) s->media->thread=platform_thread(media_work,s->media,0,PLATFORM_COMPUTE); // virtual time decodes at once
    return s->media;
}
static void decoder_close(Media *m,Decoder *d) {
    for (;;) { host_lock(&m->lock,1); if (!d->busy) break; host_unlock(&m->lock); platform_sleep(50); }
    for (;d->unit_count;d->unit_count--) { free(d->unit[d->unit_head].data); d->unit_head=(d->unit_head+1)%UNITS; }
    for (;d->out_count;d->out_count--) { codec_free(d->output[d->out_head]); d->out_head=(d->out_head+1)%OUTPUTS; }
    codec_close(d->codec);
    memset(d,0,sizeof *d);
    host_unlock(&m->lock);
}
static void media_free(Session *s) {
    if (!s->media) return;
    __atomic_store_n(&s->media->quit,1,__ATOMIC_RELEASE);
    if (s->media->thread) platform_join(s->media->thread);
    s->report->media_us=s->media->work_us;
    for (unsigned i=0;i<DECODERS;i++) if (s->media->decoder[i].id) decoder_close(s->media,s->media->decoder+i);
    free(s->media); s->media=NULL;
}
static void aio_events(Session *);
static int media_active(Session *s) { // something will still happen without help from the title
    Media *m=s->media; int on=0;
    if (s->aio.count) return 1;
    if (!m) return 0;
    host_lock(&m->lock,1);
    for (unsigned i=0;i<DECODERS;i++) { const Decoder *d=m->decoder+i; on|=d->id && (d->say_count || (d->unit_count && d->out_count+4<=OUTPUTS)); }
    host_unlock(&m->lock);
    return on;
}
// Gives the next message of each decoder to its guest thread. Called between thread slices.
static void media_events(Session *s) {
    Media *m=s->media;
    aio_events(s);
    if (!m) return;
    if (!m->thread) while (media_step(m)) {}
    for (unsigned i=0;i<DECODERS;i++) {
        Decoder *d=m->decoder+i; int busy=0;
        if (!d->id) continue;
        for (unsigned k=1;k<THREADS;k++) busy|=s->threads[k].id==MEDIA_THREAD+i && s->threads[k].state!=UNUSED;
        if (busy) continue;
        host_lock(&m->lock,1);
        MediaMessage say={0,0}; int have=d->say_count>0;
        if (have) say=d->message[d->say_head];
        host_unlock(&m->lock);
        if (!have) continue;
        GuestThread *t;
        uint32_t tls=new_tls(s);
        if (create_thread(&s->threads[0].cpu,s,d->opd,tls?tls+0x7030:0,d->id,0,d->priority,d->stack,0,&t)) { if (tls) heap_free(s,tls); return; }
        --s->report->workers;
        t->id=MEDIA_THREAD+i; t->tls=tls; t->state=READY;
        static const uint8_t video[]={0,1,2,3},sound[]={0,1,3,2};
        t->cpu.gpr[4]=(d->video?video:sound)[say.say]; t->cpu.gpr[5]=say.value; t->cpu.gpr[6]=d->argument;
        host_lock(&m->lock,1);
        d->say_head=(d->say_head+1)%MESSAGES; d->say_count--;
        host_unlock(&m->lock);
    }
}
static Decoder *find_decoder(Session *s,uint64_t id,int video) { for (unsigned i=0;s->media && i<DECODERS;i++) if (id && s->media->decoder[i].id==(uint32_t)id && s->media->decoder[i].video==video) return s->media->decoder+i; return NULL; }
static CodecKind sound_kind(uint32_t type) {
    switch (type) { case 2: return CODEC_AC3; case 3: case 13: case 14: case 15: return CODEC_ATRAC3P; case 4: case 23: return CODEC_MP3; case 5: return CODEC_ATRAC3; case 16: case 20: case 7: return CODEC_AAC; default: return CODEC_NONE; }
}
static uint32_t media_memory(int video,uint32_t type,uint32_t level) { // bytes a title sets aside. The decoder itself only keeps item descriptions there
    if (!video) return type==1?0x20000:0x40000;
    if (type==1) return level>=40?0x2600000:level>=31?0x1200000:level>=21?0xa00000:0x500000;
    return level>=2?0x1100000:0x500000;
}
static int unit_submit(Ppu *c,Session *s,Decoder *d,uint32_t at,uint32_t size,uint64_t pts,uint64_t dts,uint64_t user,int end) {
    Media *m=s->media;
    uint8_t *copy=NULL;
    if (!end) {
        if (!(copy=malloc((size_t)size+1))) return 0;
        for (uint32_t done=0;done<size;) { // a unit may cross regions
            uint32_t n=65536-((at+done)&65535); if (n>size-done) n=size-done;
            const uint8_t *p=ppu_at(c,at+done,n);
            if (!p) { free(copy); return -1; }
            memcpy(copy+done,p,n); done+=n;
        }
    }
    host_lock(&m->lock,1);
    int ok=d->unit_count<UNITS;
    if (ok) {
        unsigned k=d->units++%64;
        d->history[k].pts=pts; d->history[k].dts=dts; d->history[k].user=user; d->history[k].address=at; d->history[k].size=size;
        d->unit[(d->unit_head+d->unit_count++)%UNITS]=(MediaUnit){copy,size,at,pts,dts,k,end};
    }
    host_unlock(&m->lock);
    if (!ok) free(copy); else ++s->report->media_units;
    return ok;
}
static CodecFrame *output_at(Session *s,Decoder *d,unsigned ahead) {
    host_lock(&s->media->lock,1);
    CodecFrame *f=ahead<d->out_count?d->output[(d->out_head+ahead)%OUTPUTS]:NULL;
    host_unlock(&s->media->lock);
    return f;
}
static void output_drop(Session *s,Decoder *d) {
    host_lock(&s->media->lock,1);
    CodecFrame *f=d->output[d->out_head]; d->out_head=(d->out_head+1)%OUTPUTS; d->out_count--;
    if (d->item_ahead) d->item_ahead--;
    host_unlock(&s->media->lock);
    codec_free(f);
}
static uint32_t next_item(Ppu *c,Decoder *d) { uint32_t at=d->memory+d->items++%ITEMS*ITEM_BYTES; uint8_t *p=ppu_at(c,at,ITEM_BYTES); if (p) { memset(p,0,ITEM_BYTES); ppu_dirty(c,at,ITEM_BYTES); } return p?at:0; }
static uint32_t sound_bytes(const Decoder *d) { return d->word==2 || (d->type==4 && d->word==3) || (d->type==2 && d->word==0)?2:4; }
static PpuStatus adec_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr; uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4];
    switch (g[11]) {
    case H_CELLADECQUERYATTR: {
        if (!a || !b) return reply(c,ADEC_ERROR+3);
        if (!pointer(c,a,4,4) || !pointer(c,b,12,4)) return PPU_BAD_ADDRESS;
        uint32_t type=get32(c,a);
        if (type>=32) return reply(c,ADEC_ERROR+3);
        if (type!=1 && !codec_available(sound_kind(type))) { snprintf(s->report->module_path,sizeof s->report->module_path,"sound decoder %u",(unsigned)type); return reply(c,ADEC_ERROR+1); }
        ppu_write32(c,b,media_memory(0,type,0)); ppu_write32(c,b+4,0x4890000); ppu_write32(c,b+8,0x20070323);
        return reply(c,0);
    }
    case H_CELLADECOPEN: case H_CELLADECOPENEX: { // type, resource, callback, handle*
        int ex=g[11]==H_CELLADECOPENEX;
        if (!a || !b || !g[5] || !g[6]) return reply(c,ADEC_ERROR+3);
        if (!pointer(c,a,4,4) || !pointer(c,b,ex?40:20,4) || !pointer(c,g[5],8,4) || !pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        uint32_t type=get32(c,a),size=get32(c,b),memory=get32(c,b+4),prio=get32(c,b+8),stack=get32(c,b+(ex?12:16)),opd=get32(c,g[5]);
        CodecKind kind=sound_kind(type);
        if (type>=32 || !memory || prio>=0xa00 || stack<0x1000 || !opd) return reply(c,ADEC_ERROR+3);
        if (size<media_memory(0,type,0) || (type!=1 && !codec_available(kind))) return reply(c,ADEC_ERROR+1);
        if (!pointer(c,memory,ITEMS*ITEM_BYTES,1)) return PPU_BAD_ADDRESS;
        Media *m=media_open(s); unsigned i=0;
        while (m && i<DECODERS && m->decoder[i].id) i++;
        if (!m || i==DECODERS) return reply(c,ADEC_ERROR+1);
        m->decoder[i]=(Decoder){.id=(memory+127)&~127u,.type=(int)type,.kind=kind,.opd=opd,.argument=get32(c,g[5]+4),.memory=(memory+127)&~127u,.stack=stack,.priority=(int)prio};
        ppu_write32(c,g[6],m->decoder[i].id);
        return reply(c,0);
    }
    }
    Decoder *d=find_decoder(s,a,0);
    if (!d) return reply(c,ADEC_ERROR+3);
    switch (g[11]) {
    case H_CELLADECCLOSE: decoder_close(s->media,d); return reply(c,0);
    case H_CELLADECSTARTSEQ: {
        if (d->sequence) return reply(c,ADEC_ERROR+2);
        CodecSetup p={0};
        #define W(n) get32(c,(uint64_t)b+4*(n))
        if (!b || !pointer(c,b,16,1)) return reply(c,ADEC_ERROR+3);
        switch (d->type) {
        case 1: { static const uint8_t channels[]={0,1,0,2,3,3,4,4,5,6,7,8}; static const int rates[]={0,48000,16000,96000,192000,8000}; // channels, rate, bits
            if (!W(0) || W(0)>11 || !channels[W(0)] || !W(1) || W(1)>5 || !W(2) || W(2)>3) return reply(c,ADEC_ERROR+3);
            p.channels=channels[W(0)]; p.rate=rates[W(1)]; d->word=W(2)==1?16:24; break; }
        case 2: d->word=ts8(c,b); break;
        case 4: case 23: d->word=W(0); break;
        case 5: p.channels=(int)W(0); p.joint=(int)W(1); p.block=(int)W(2); p.rate=44100; d->word=W(3); if (p.channels<1 || p.channels>2 || p.block<1 || p.block>4096) return reply(c,ADEC_ERROR+3); break;
        case 3: case 13: case 14: case 15: { static const uint8_t channels[]={0,1,2,3,4,6,7,8}; // rate, channel configuration, outputs, bytes, ...
            p.rate=(int)W(0); p.channels=channels[W(1)&7]; p.block=(int)W(3); d->word=W(5); if (!p.channels || p.block<1 || p.block>8192) return reply(c,ADEC_ERROR+3);
            p.raw=ts8(c,b+25)!=0; break; }
        default: { static const int rates[]={96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000,7350,0,0,0}; // AAC: configuration, rate index, profile
            p.raw=d->type==16 || d->type==20?W(0)==2:0; if (p.raw) { p.rate_index=(int)W(1)&15; p.rate=rates[p.rate_index]; p.profile=(int)W(2)&3; p.channels=2; } }
        }
        #undef W
        d->setup=p;
        if (d->type!=1) { codec_close(d->codec); if (!(d->codec=codec_open(d->kind,&p))) return reply(c,ADEC_ERROR+1); }
        d->sequence=1; d->item_ahead=0;
        return reply(c,0);
    }
    case H_CELLADECENDSEQ:
        if (!d->sequence) return reply(c,ADEC_ERROR+2);
        if (unit_submit(c,s,d,0,0,0,0,0,1)<=0) return again(c,s);
        d->sequence=0;
        return reply(c,0);
    case H_CELLADECDECODEAU: { // {address, size, pts, user}
        if (!b) return reply(c,ADEC_ERROR+3);
        if (!pointer(c,b,24,4)) return PPU_BAD_ADDRESS;
        uint32_t at=get32(c,b),size=get32(c,b+4);
        if (!size || !at) return reply(c,ADEC_ERROR+3);
        if (!d->sequence) return reply(c,ADEC_ERROR+2);
        if (d->out_count+d->unit_count>=OUTPUTS-4) return reply(c,ADEC_ERROR+4);
        uint32_t skip=d->kind==CODEC_ATRAC3P && d->setup.raw && size>8?8:0; // ATS header
        int rc=unit_submit(c,s,d,at+skip,size-skip,get64(c,b+8),0,get64(c,b+16),0);
        return rc<0?PPU_BAD_ADDRESS:reply(c,rc?0:ADEC_ERROR+4);
    }
    case H_CELLADECGETPCMITEM: {
        if (!b) return reply(c,ADEC_ERROR+1);
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        CodecFrame *f=output_at(s,d,d->item_ahead);
        if (!f) return reply(c,ADEC_ERROR+5);
        uint32_t at=next_item(c,d);
        if (!at) return PPU_BAD_ADDRESS;
        d->item_ahead++;
        ppu_write32(c,at,d->items-1); ppu_write32(c,at+4,0); ppu_write32(c,at+8,at); ppu_write32(c,at+12,f->samples*f->channels*sound_bytes(d)); ppu_write32(c,at+16,at+48);
        ppu_write32(c,at+24,d->history[f->tag].address); ppu_write32(c,at+28,d->history[f->tag].size); put64(c,at+32,d->history[f->tag].pts); put64(c,at+40,d->history[f->tag].user);
        switch (d->type) { // what the decoder read from the stream
        case 1: { static const uint8_t code[]={0,1,3,4,7,8,9,10,11}; ppu_write32(c,at+48,code[f->channels&7]); ppu_write32(c,at+52,f->rate==48000?1:f->rate==96000?3:f->rate==192000?4:2); ppu_write32(c,at+56,f->samples*f->channels*4); break; }
        case 5: ppu_write32(c,at+48,f->channels); ppu_write32(c,at+52,(uint32_t)d->setup.joint); ppu_write32(c,at+56,(uint32_t)d->setup.block); break;
        case 3: case 13: case 14: case 15: ppu_write32(c,at+48,f->rate); ppu_write32(c,at+52,f->channels<5?f->channels:f->channels-1); ppu_write32(c,at+56,(uint32_t)d->setup.block); break;
        case 4: case 23: ppu_write32(c,at+48,get32(c,d->history[f->tag].address)); break;
        case 16: case 20: case 7: ppu_write32(c,at+48,f->rate); ppu_write32(c,at+52,f->channels); ppu_write32(c,at+56,f->channels>2?3:f->channels); break;
        }
        ppu_write32(c,b,at);
        return reply(c,0);
    }
    case H_CELLADECGETPCM: {
        CodecFrame *f=output_at(s,d,0);
        if (!f) return reply(c,ADEC_ERROR+5);
        uint32_t bytes=sound_bytes(d),n=f->samples*f->channels;
        if (b) {
            if (!pointer(c,b,n*bytes,1)) return PPU_BAD_ADDRESS;
            uint8_t *p=ppu_at(c,b,n*bytes);
            for (uint32_t i=0;i<n;i++) {
                float v=f->sound[i];
                if (bytes==2) { int q=(int)lrintf(v*32768.f); q=q>32767?32767:q<-32768?-32768:q; p[2*i]=(uint8_t)(q>>8); p[2*i+1]=(uint8_t)q; }
                else { uint32_t w; memcpy(&w,&v,4); p[4*i]=(uint8_t)(w>>24); p[4*i+1]=(uint8_t)(w>>16); p[4*i+2]=(uint8_t)(w>>8); p[4*i+3]=(uint8_t)w; }
            }
            ppu_dirty(c,b,n*bytes);
        }
        output_drop(s,d);
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
}
static PpuStatus vdec_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr; uint32_t a=(uint32_t)g[3],b=(uint32_t)g[4];
    switch (g[11]) {
    case H_CELLVDECQUERYATTR: case H_CELLVDECQUERYATTREX: {
        if (!a || !b) return reply(c,VDEC_ERROR+1);
        if (!pointer(c,a,8,4) || !pointer(c,b,16,4)) return PPU_BAD_ADDRESS;
        uint32_t type=get32(c,a);
        if (type>1) { snprintf(s->report->module_path,sizeof s->report->module_path,"video decoder %u",(unsigned)type); return reply(c,VDEC_ERROR+1); }
        if (!codec_available(type?CODEC_H264:CODEC_MPEG2)) { snprintf(s->report->module_path,sizeof s->report->module_path,"video decoder %u",(unsigned)type); return reply(c,VDEC_ERROR+0x80); }
        ppu_write32(c,b,media_memory(1,type,get32(c,a+4))); set8(c,b+4,UNITS); ppu_write32(c,b+8,0x4890000); ppu_write32(c,b+12,0x3000000);
        return reply(c,0);
    }
    case H_CELLVDECOPEN: case H_CELLVDECOPENEX: { // type, resource, callback, handle*
        if (!a || !b || !g[5] || !g[6]) return reply(c,VDEC_ERROR+1);
        if (!pointer(c,a,8,4) || !pointer(c,b,24,4) || !pointer(c,g[5],8,4) || !pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        uint32_t type=get32(c,a),memory=get32(c,b),size=get32(c,b+4),opd=get32(c,g[5]);
        if (type>1 || !memory || !opd || size<media_memory(1,type,get32(c,a+4))) return reply(c,VDEC_ERROR+1);
        CodecKind kind=type?CODEC_H264:CODEC_MPEG2;
        if (!codec_available(kind)) return reply(c,VDEC_ERROR+0x80);
        if (!pointer(c,memory,ITEMS*ITEM_BYTES,1)) return PPU_BAD_ADDRESS;
        Media *m=media_open(s); unsigned i=0;
        while (m && i<DECODERS && m->decoder[i].id) i++;
        if (!m || i==DECODERS) return reply(c,VDEC_ERROR+0x80);
        uint32_t stack=get32(c,b+12);
        m->decoder[i]=(Decoder){.id=0xf0000000u+((++m->serial&0xffff)<<8)+i,.video=1,.type=(int)type,.kind=kind,.opd=opd,.argument=get32(c,g[5]+4),.memory=memory,.stack=stack<4096?4096:stack,.priority=(int)get32(c,b+8)};
        ppu_write32(c,g[6],m->decoder[i].id);
        return reply(c,0);
    }
    }
    Decoder *d=find_decoder(s,a,1);
    if (!d) return reply(c,VDEC_ERROR+1);
    switch (g[11]) {
    case H_CELLVDECCLOSE: decoder_close(s->media,d); return reply(c,0);
    case H_CELLVDECSTARTSEQ:
        if (d->sequence) return reply(c,VDEC_ERROR+2);
        codec_close(d->codec);
        if (!(d->codec=codec_open(d->kind,NULL))) return reply(c,VDEC_ERROR+0x80);
        d->sequence=1; d->rate_code=0;
        return reply(c,0);
    case H_CELLVDECENDSEQ:
        if (!d->sequence) return reply(c,VDEC_ERROR+2);
        if (unit_submit(c,s,d,0,0,0,0,0,1)<=0) return again(c,s);
        d->sequence=0;
        return reply(c,0);
    case H_CELLVDECDECODEAU: { // mode, {address, size, pts, dts, user, reserved}
        uint32_t at=(uint32_t)g[5];
        if (!at) return reply(c,VDEC_ERROR+1);
        if (!pointer(c,at,40,4)) return PPU_BAD_ADDRESS;
        if (!get32(c,at) || !get32(c,at+4)) return reply(c,VDEC_ERROR+1);
        if (!d->sequence) return reply(c,VDEC_ERROR+2);
        if (b) return PPU_UNSUPPORTED; // skipping modes
        int rc=unit_submit(c,s,d,get32(c,at),get32(c,at+4),get64(c,at+8),get64(c,at+16),get64(c,at+24),0);
        return rc<0?PPU_BAD_ADDRESS:reply(c,rc?0:VDEC_ERROR+3);
    }
    case H_CELLVDECSETFRAMERATE: if (((uint32_t)b&0x87)!=(uint32_t)b) return reply(c,VDEC_ERROR+1); d->rate_code=b; return reply(c,0);
    case H_CELLVDECGETPICITEM: {
        if (!b) return reply(c,VDEC_ERROR+1);
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        CodecFrame *f=output_at(s,d,d->item_ahead);
        if (!f) return reply(c,VDEC_ERROR+4);
        uint32_t at=next_item(c,d),x=at+0x60;
        if (!at) return PPU_BAD_ADDRESS;
        d->item_ahead++;
        const CodecPicture *p=&f->picture; unsigned rate=d->rate_code&0x80?d->rate_code&7:p->rate_code;
        ppu_write32(c,at,(uint32_t)d->type); ppu_write32(c,at+4,d->memory+ITEMS*ITEM_BYTES); ppu_write32(c,at+8,(uint32_t)codec_picture_size(f,PICTURE_YUV420)); set8(c,at+12,1);
        put64(c,at+16,d->history[f->tag].pts); put64(c,at+24,UINT64_MAX); put64(c,at+32,d->history[f->tag].dts); put64(c,at+40,UINT64_MAX); put64(c,at+48,d->history[f->tag].user);
        ppu_write32(c,at+72,x);
        put16g(c,x,f->width); put16g(c,x+2,f->height);
        if (d->type) {
            const uint8_t v[]={p->type,3,p->idr,p->sar}; guest_store(c,x+4,v,4);
            put16g(c,x+8,p->sar_height); put16g(c,x+10,p->sar_width); set8(c,x+12,p->structure); put16g(c,x+14,(uint16_t)p->order[0]); put16g(c,x+16,(uint16_t)p->order[1]);
            const uint8_t w[]={p->vui,p->frame_mbs_only,p->signal,p->video_format,p->full_range,p->colour,p->primaries,p->transfer,p->matrix,p->timing,(uint8_t)rate,p->fixed_rate,p->low_delay,p->cabac}; guest_store(c,x+18,w,14);
        } else {
            const uint8_t v[]={p->aspect,(uint8_t)(rate+1),p->progressive_sequence,p->low_delay,5,p->primaries!=2,p->primaries,p->transfer,p->matrix}; guest_store(c,x+4,v,9);
            set8(c,x+18,p->type); set8(c,x+20,p->progressive?3:3); set8(c,x+22,p->top_first); set8(c,x+23,p->repeat_first); set8(c,x+24,p->progressive);
        }
        ppu_write32(c,b,at);
        return reply(c,0);
    }
    case H_CELLVDECGETPICTURE: {
        if (!b) return reply(c,VDEC_ERROR+1);
        if (!pointer(c,b,12,4)) return PPU_BAD_ADDRESS;
        uint32_t format=get32(c,b),matrix=get32(c,b+4),out=(uint32_t)g[5];
        if (format>3 || matrix>1) return reply(c,VDEC_ERROR+1);
        CodecFrame *f=output_at(s,d,0);
        if (!f) return reply(c,VDEC_ERROR+4);
        if (out) {
            size_t n=codec_picture_size(f,(int)format);
            uint8_t *p=ppu_at(c,out,n);
            if (!p) return PPU_BAD_ADDRESS;
            codec_picture(f,(int)format,(int)matrix,(uint8_t)ts8(c,b+8),p);
            ppu_dirty(c,out,n);
            ++s->report->media_pictures;
        }
        output_drop(s,d);
        return reply(c,0);
    }
    }
    return PPU_UNSUPPORTED;
}
