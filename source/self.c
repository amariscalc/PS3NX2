// SPDX-License-Identifier: MIT
#include "self.h"
#include <stdlib.h>
#include <string.h>

enum { SELF_LIMIT=128*1024*1024 };
static uint64_t be(const uint8_t *p,unsigned n) { uint64_t v=0; while (n--) v=v<<8|*p++; return v; }
static int within(uint64_t off,uint64_t len,uint64_t limit) { return off<=limit && len<=limit-off; }

// RFC 1950/1951 decoder.
typedef struct { const uint8_t *in; size_t size,pos; uint32_t bits; unsigned count; int bad; } Bits;
static unsigned take(Bits *b,unsigned n) {
    while (b->count<n) {
        if (b->pos>=b->size) { b->bad=1; return 0; }
        b->bits|=(uint32_t)b->in[b->pos++]<<b->count;
        b->count+=8;
    }
    unsigned v=b->bits&((1u<<n)-1);
    b->bits>>=n;
    b->count-=n;
    return v;
}
typedef struct { uint16_t count[16],symbol[288]; } Huffman;
static int build(Huffman *h,const uint8_t *length,unsigned n) {
    uint16_t offset[16]={0};
    memset(h->count,0,sizeof h->count);
    for (unsigned i=0;i<n;i++) ++h->count[length[i]];
    int left=1;
    h->count[0]=0;
    for (unsigned i=1;i<16;i++) if ((left=left*2-h->count[i])<0) return 0;
    for (unsigned i=1;i<15;i++) offset[i+1]=offset[i]+h->count[i];
    for (unsigned i=0;i<n;i++) if (length[i]) h->symbol[offset[length[i]]++]=(uint16_t)i;
    return 1;
}
static int decode(Bits *b,const Huffman *h) {
    int code=0,first=0,index=0;
    for (unsigned len=1;len<16 && !b->bad;len++) {
        code|=(int)take(b,1);
        int n=h->count[len];
        if (code-n<first) return h->symbol[index+code-first];
        index+=n;
        first=(first+n)<<1;
        code<<=1;
    }
    b->bad=1;
    return -1;
}
size_t self_inflate(const uint8_t *in,size_t size,uint8_t *out,size_t cap) {
    static const uint16_t base[]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint8_t extra[]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t dbase[]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    if (size<6 || (in[0]&15)!=8 || (in[0]*256u+in[1])%31 || (in[1]&32)) return 0;
    Bits b={.in=in,.size=size,.pos=2};
    size_t n=0;
    unsigned last;
    do {
        last=take(&b,1);
        unsigned type=take(&b,2);
        if (b.bad || type==3) return 0;
        if (!type) {
            b.bits=b.count=0;
            if (!within(b.pos,4,size)) return 0;
            unsigned len=in[b.pos]|(unsigned)in[b.pos+1]<<8,inv=in[b.pos+2]|(unsigned)in[b.pos+3]<<8;
            b.pos+=4;
            if ((len^inv)!=65535 || !within(b.pos,len,size) || len>cap-n) return 0;
            memcpy(out+n,in+b.pos,len);
            n+=len;
            b.pos+=len;
            continue;
        }
        uint8_t length[320]={0};
        Huffman lit,dist;
        unsigned nl=288,nd=30;
        if (type==1) {
            for (unsigned i=0;i<288;i++) length[i]=i<144?8:i<256?9:i<280?7:8;
            memset(length+288,5,30);
        } else {
            static const uint8_t order[]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            nl=take(&b,5)+257;
            nd=take(&b,5)+1;
            unsigned nc=take(&b,4)+4,i=0;
            uint8_t cl[19]={0};
            for (unsigned k=0;k<nc;k++) cl[order[k]]=(uint8_t)take(&b,3);
            Huffman lengths;
            if (b.bad || nl>286 || nd>30 || !build(&lengths,cl,19)) return 0;
            while (i<nl+nd) {
                int s=decode(&b,&lengths);
                if (b.bad) return 0;
                if (s<16) { length[i++]=(uint8_t)s; continue; }
                uint8_t v=0;
                unsigned repeat;
                if (s==16) { if (!i) return 0; v=length[i-1]; repeat=3+take(&b,2); }
                else repeat=s==17?3+take(&b,3):11+take(&b,7);
                if (repeat>nl+nd-i) return 0;
                memset(length+i,v,repeat);
                i+=repeat;
            }
        }
        if (!build(&lit,length,nl) || !build(&dist,length+nl,nd)) return 0;
        for (;;) {
            int s=decode(&b,&lit);
            if (b.bad) return 0;
            if (s<256) { if (n==cap) return 0; out[n++]=(uint8_t)s; continue; }
            if (s==256) break;
            s-=257;
            if (s>28) return 0;
            unsigned len=base[s]+take(&b,extra[s]);
            int d=decode(&b,&dist);
            if (b.bad || d<0 || d>29) return 0;
            size_t back=dbase[d]+take(&b,d<4?0:(unsigned)d/2-1);
            if (b.bad || back>n || len>cap-n) return 0;
            for (;len;len--,n++) out[n]=out[n-back];
        }
    } while (!last);
    b.bits=b.count=0;
    if (!within(b.pos,4,size)) return 0;
    uint32_t x=1,y=0;
    for (size_t i=0;i<n;i++) { x=(x+out[i])%65521; y=(y+x)%65521; }
    return be(in+b.pos,4)==((uint64_t)y<<16|x)?n:0;
}

int self_detect(const uint8_t *f,size_t n) { return n>=32 && !memcmp(f,"SCE\0",4); }
int self_encrypted(const uint8_t *f,size_t n) { return self_detect(f,n) && !(be(f+8,2)&0x8000); }
const char *self_status(SelfStatus s) {
    switch (s) {
    case SELF_OK: return "OK";
    case SELF_NOT_SELF: return "Not a SELF container";
    case SELF_ENCRYPTED: return "Encrypted SELF. Provide a decrypted PPC64 ELF";
    case SELF_INFLATE: return "SELF segment decompression failed";
    case SELF_MEMORY: return "Insufficient memory for SELF";
    default: return "Malformed SELF container";
    }
}
SelfStatus self_extract(const uint8_t *f,size_t n,uint8_t **result,size_t *result_size) {
    if (!self_detect(f,n)) return SELF_NOT_SELF;
    if (be(f+4,4)!=2 || be(f+10,2)!=1 || n<112) return SELF_FORMAT;
    if (self_encrypted(f,n)) return SELF_ENCRYPTED;
    uint64_t header=be(f+16,8),eh=be(f+48,8),ph=be(f+56,8),ext=be(f+72,8);
    if (header>n || !within(eh,64,header) || memcmp(f+eh,"\177ELF\2\2",6)) return SELF_FORMAT;
    unsigned count=(unsigned)be(f+eh+56,2);
    uint64_t table=be(f+eh+32,8);
    if (be(f+eh+54,2)!=56 || !count || count>64 || !within(ph,56u*count,header) || !within(ext,32u*count,header))
        return SELF_FORMAT;
    uint64_t total=64;
    if (table>SELF_LIMIT || table<64) return SELF_FORMAT;
    if (table+56u*count>total) total=table+56u*count;
    for (unsigned i=0;i<count;i++) {
        uint64_t off=be(f+ph+56*i+8,8),len=be(f+ph+56*i+32,8);
        if (off>SELF_LIMIT || len>SELF_LIMIT-off) return SELF_FORMAT;
        if (len && off+len>total) total=off+len;
    }
    uint8_t *elf=calloc(1,(size_t)total);
    if (!elf) return SELF_MEMORY;
    memcpy(elf,f+eh,64);
    // Section headers are optional in the container and unused by the loader.
    memset(elf+40,0,8);
    memset(elf+58,0,6);
    SelfStatus status=SELF_OK;
    for (unsigned i=0;i<count && status==SELF_OK;i++) {
        const uint8_t *p=f+ph+56*i,*e=f+ext+32*i;
        uint64_t off=be(p+8,8),len=be(p+32,8),at=be(e,8),stored=be(e+8,8),kind=be(e+16,4);
        // Program headers nested in a loaded segment carry no data of their own.
        if (!len) continue;
        if (!stored || at<header) {
            uint32_t type=(uint32_t)be(p,4);
            if (type==1 || type==0x700000a4) status=SELF_FORMAT; // required data is missing
            continue;
        }
        if (!within(at,stored,n)) status=SELF_FORMAT;
        else if (kind==2) { if (self_inflate(f+at,(size_t)stored,elf+off,(size_t)len)!=len) status=SELF_INFLATE; }
        else if (kind!=1 || stored<len) status=SELF_FORMAT;
        else memcpy(elf+off,f+at,(size_t)len);
    }
    // Segments may cover the header area. The container copy is authoritative.
    if (status==SELF_OK) {
        memcpy(elf,f+eh,40);
        memcpy(elf+table,f+ph,56u*count);
    }
    if (status!=SELF_OK) { free(elf); return status; }
    *result=elf;
    *result_size=(size_t)total;
    return SELF_OK;
}
