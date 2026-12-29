// SPDX-License-Identifier: MIT
#include "rpcs3_ppu.h"
#include "raw_spu.h"
extern "C" {
#include "ppu.h"
}
#include "Emu/Cell/SPUOpcodes.h"
#include <bit>
#include <cstdlib>
#include <cstring>

// Words and lanes are host integers, with lane zero the preferred BE word.
struct RawSpu {
    u32 r[128][4], words[65536];
    u32 in[4], count, out, pc, stop, mfc[8];
    bool full, running, tag_ready;
    Ppu memory; // address translation only
    SpuStats *stats;
};

RawSpu *raw_create(uint8_t *ram, size_t size, SpuStats *stats) {
    auto *s=static_cast<RawSpu*>(std::calloc(1,sizeof(RawSpu)));
    if (s) { ppu_init(&s->memory,ram,size,0); s->stats=stats; }
    return s;
}
RawSpu *raw_attach(Ppu *cpu, SpuStats *stats) {
    auto *s=raw_create(nullptr,0,stats);
    if (s) s->memory.map=cpu->map;
    return s;
}
int raw_running(const RawSpu *s) { return s && s->running; }
void raw_destroy(RawSpu *s) { std::free(s); }

// Local store and problem-state registers relative to each RawSPU base.
int raw_word(RawSpu *s, u32 off, int write, u32 *v) {
    if (!s || (off&3)) return SPU_INVALID;
    if (off<0x40000) {
        if (write) s->words[off/4]=*v;
        else *v=s->words[off/4];
        return SPU_OK;
    }
    if (write) {
        switch(off) {
        case 0x4400c:
            if (s->count==4) return SPU_INVALID;
            s->in[s->count++]=*v;
            break;
        case 0x4401c:
            if (*v>1) return SPU_INVALID;
            s->running=*v!=0;
            s->stop=0;
            break;
        case 0x44034:
            if (s->running || (*v & ~0x3fffcu)) return SPU_INVALID;
            s->pc=*v;
            break;
        default: return SPU_UNKNOWN;
        }
    } else {
        switch(off) {
        case 0x44004:
            if (!s->full) return SPU_INVALID;
            *v=s->out; s->full=false; break;
        case 0x44014: *v=((4-s->count)<<8) | unsigned(s->full); break;
        case 0x44024: *v=s->running?1:s->stop; break;
        case 0x44034: *v=s->pc; break;
        default: return SPU_UNKNOWN;
        }
    }
    return SPU_OK;
}

static int dma(RawSpu& s,u32 command) {
    const u32 local=s.mfc[0], ea=s.mfc[2], n=s.mfc[3];
    if (command!=0x40 && command!=0x20) return SPU_UNKNOWN;
    if (s.mfc[1] || s.mfc[4]>=32 || !n || n>16384 || ((local|ea|n)&15) ||
        local>sizeof(s.words)-n) return SPU_INVALID;
    uint8_t *ram=ppu_at(&s.memory,ea,n);
    if (!ram) return SPU_INVALID;
    if (command==0x40) s.stats->get_bytes+=n;
    else s.stats->put_bytes+=n;
    for (u32 i=0;i<n;i+=4) {
        auto &w=s.words[(local+i)/4];
        auto *p=ram+i;
        if(command==0x40) w=(u32(p[0])<<24)|(u32(p[1])<<16)|(u32(p[2])<<8)|p[3];
        else { p[0]=w>>24; p[1]=w>>16; p[2]=w>>8; p[3]=w; }
    }
    if (command==0x20) ppu_dirty(&s.memory,ea,n);
    return SPU_OK;
}

int raw_tick(RawSpu *ptr) {
    if (!ptr || !ptr->running) return SPU_OK;
    RawSpu &s=*ptr;
    auto &stats=*s.stats;
    for (unsigned i=0;i<16 && s.running;i++) {
        if (stats.limit!=UINT32_MAX && stats.steps>=1000000) return SPU_LIMIT;
        stats.pc=s.pc;
        stats.opcode=s.words[s.pc/4];
        spu_opcode_t op{stats.opcode};
        auto &dst=s.r[op.rt];
        const auto &src=s.r[op.ra];
        const u32 id=spu_decode(op.opcode), ch=op.ra;
        if (!id && op.opcode<0x4000) {
            s.stop=(op.opcode<<16)|2;
            s.running=false;
        } else if (id==0xd || id==0xf) {
            u32 v=0;
            if (id==0xf) {
                if (ch==29) v=s.count;
                else if (ch==28) v=!s.full;
                else if (ch==24) v=s.tag_ready;
                else return SPU_UNKNOWN;
            } else if (ch==29) {
                if (!s.count) return SPU_OK;
                v=s.in[0]; --s.count;
                std::memmove(s.in,s.in+1,s.count*sizeof(u32));
                ++stats.received;
            } else if (ch==24) {
                if (!s.tag_ready) return SPU_OK;
                s.tag_ready=false; v=s.mfc[6];
            } else return SPU_UNKNOWN;
            dst[0]=v; dst[1]=dst[2]=dst[3]=0;
        } else if (id==0x10d) {
            if (ch==28) {
                if (s.full) return SPU_OK;
                s.out=dst[0]; s.full=true; ++stats.sent;
            } else if (ch==21) {
                int rc=dma(s,dst[0]);
                if (rc) return rc;
            } else if (ch==23) {
                if (dst[0]>2) return SPU_INVALID;
                s.tag_ready=true; // all supported DMA commands finish synchronously
            } else if (ch>=16 && ch<=22) s.mfc[ch-16]=dst[0];
            else return SPU_UNKNOWN;
        } else if (id==1 || id==0x201) {
            // LNOP and NOP consume a cycle.
        } else if ((id>>7)==8) {
            for (unsigned k=0;k<4;k++) {
                const u32 mask=s.r[op.rc][k];
                s.r[op.rt4][k]=(src[k]&~mask)|(s.r[op.rb][k]&mask);
            }
        } else if ((id>>2)==0x81 || (id>>2)==0x82 || (id>>2)==0xc1) {
            for (auto &v:dst) {
                if ((id>>2)==0x81) v=static_cast<u32>(op.si16);
                else if ((id>>2)==0x82) v=static_cast<u32>(op.i16)<<16;
                else v|=op.i16;
            }
        } else if ((id>>4)==0x21) {
            for(auto &v:dst) v=op.i18;
        } else if ((id>>3)==0x1c) {
            for(unsigned k=0;k<4;k++) dst[k]=src[k]+static_cast<u32>(op.si10);
        } else if ((id>>2)==0x60 || (id>>2)==0x62 || (id>>2)==0x66 ||
                   id==0x1a8 || id==0x1a9) {
            const bool indirect=id==0x1a8 || id==0x1a9;
            if (indirect && op.de) return SPU_UNKNOWN;
            const u32 target=indirect?(src[0]&0x3fffc):
                spu_branch_target((id>>2)==0x66?s.pc:0,op.i16);
            if ((id>>2)==0x62 || (id>>2)==0x66 || id==0x1a9) {
                dst[0]=spu_branch_target(s.pc,1);
                dst[1]=dst[2]=dst[3]=0;
            }
            s.pc=target;
            ++stats.steps;
            continue;
        } else if ((id>>2)==0x64 || (id>>2)==0x40 || (id>>2)==0x42) {
            const bool take=(id>>2)==0x64 || ((id>>2)==0x42)==(dst[0]!=0);
            if (take) {
                ++stats.steps;
                s.pc=spu_branch_target(s.pc,static_cast<u32>(op.si16));
                continue;
            }
        } else if ((id>>3)==0x24 || (id>>3)==0x34 || id==0x144 || id==0x1c4 ||
                   (id>>2)==0x41 || (id>>2)==0x61 || (id>>2)==0x47 || (id>>2)==0x67) {
            u32 addr;
            if (id==0x144 || id==0x1c4) addr=(src[0]+s.r[op.rb][0])&0x3fff0;
            else if ((id>>3)==0x24 || (id>>3)==0x34)
                addr=(src[0]+static_cast<u32>(op.si10)*16)&0x3fff0;
            else addr=spu_ls_target(((id>>2)&7)==7?s.pc:0,op.i16);
            const bool store=(id>>3)==0x24 || id==0x144 || (id>>2)==0x41 || (id>>2)==0x47;
            for(unsigned k=0;k<4;k++) {
                auto &word=s.words[addr/4+k];
                if (store) word=dst[k]; else dst[k]=word;
            }
        } else {
            for (unsigned k=0;k<4;k++) {
                const u32 a=src[k], b=s.r[op.rb][k];
                const u32 im=static_cast<u32>(op.si10);
                const unsigned shift=((id&0x20)?static_cast<u32>(op.i7):b)&63;
                switch (id) {
                case 0x58: case 0x78: dst[k]=std::rotl(a,int(shift)); break;
                case 0x59: case 0x79: dst[k]=u32(u64(a)>>((-shift)&63)); break;
                case 0x5a: case 0x7a: dst[k]=u32(s64(s32(a))>>((-shift)&63)); break;
                case 0x5b: case 0x7b: dst[k]=u32(u64(a)<<shift); break;
                case 0x2a5: dst[k]=std::countl_zero(a); break;
                case 0x2b4:
                    dst[k]=0;
                    for (unsigned j=0;j<32;j+=8)
                        dst[k]|=u32(std::popcount((a>>j)&255u))<<j;
                    break;
                case 0xc9: dst[k]=~(a&b); break;
                case 0x249: dst[k]=~(a^b); break;
                case 0x3c4: dst[k]=u32(s32(s16(a))*s32(s16(b))); break;
                case 0x3cc: dst[k]=(a&65535u)*(b&65535u); break;
                case 0xc0: dst[k]=a+b; break;
                case 0x40: dst[k]=b-a; break;
                case 0x41: dst[k]=a|b; break;
                case 0x49: dst[k]=~(a|b); break;
                case 0xc1: dst[k]=a&b; break;
                case 0x241: dst[k]=a^b; break;
                case 0x2c1: dst[k]=a&~b; break;
                case 0x2c9: dst[k]=a|~b; break;
                case 0x240: dst[k]=static_cast<s32>(a)>static_cast<s32>(b)?~0u:0; break;
                case 0x2c0: dst[k]=a>b?~0u:0; break;
                case 0x3c0: dst[k]=a==b?~0u:0; break;
                default:
                    switch (id>>3) {
                    case 0x04: dst[k]=a|im; break;
                    case 0x05: dst[k]=a|op.duplicate_si10(); break;
                    case 0x06: dst[k]=a|op.duplicate_duplicate_si10(); break;
                    case 0x0c: dst[k]=im-a; break;
                    case 0x14: dst[k]=a&im; break;
                    case 0x15: dst[k]=a&op.duplicate_si10(); break;
                    case 0x16: dst[k]=a&op.duplicate_duplicate_si10(); break;
                    case 0x44: dst[k]=a^im; break;
                    case 0x45: dst[k]=a^op.duplicate_si10(); break;
                    case 0x46: dst[k]=a^op.duplicate_duplicate_si10(); break;
                    case 0x4c: dst[k]=s32(a)>s32(im)?~0u:0; break;
                    case 0x5c: dst[k]=a>im?~0u:0; break;
                    case 0x74: dst[k]=u32(s32(s16(a))*s32(im)); break;
                    case 0x75: dst[k]=(a&65535u)*(im&65535u); break;
                    case 0x7c: dst[k]=a==im?~0u:0; break;
                    default: return SPU_UNKNOWN;
                    }
                }
            }
        }
        ++stats.steps;
        s.pc=spu_branch_target(s.pc,1);
    }
    return SPU_OK;
}

extern "C" int rpcs3_spu_selftest(void) {
    using namespace spu_instructions;
    SpuStats stats{};
    auto *ls=raw_create(nullptr,0,&stats);
    if (!ls) return 0;
    ls->words[0]=ILA(1,0x1000);
    ls->words[1]=ILA(2,20);
    ls->words[2]=AI(3,2,2);
    ls->words[3]=(0xc0u<<21)|(3u<<14)|(2u<<7)|4u;
    ls->words[4]=STQD(4,1,-16);
    ls->words[5]=LQD(5,1,-16);
    ls->words[6]=STOP(2);
    ls->running=true;
    bool ok=raw_tick(ls)==SPU_OK && !ls->running && stats.steps==7;
    for(unsigned i=0;i<4;i++) ok=ok && ls->r[5][i]==42 && ls->words[0xff0/4+i]==42;
    raw_destroy(ls);
    return ok;
}
