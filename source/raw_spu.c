// SPDX-License-Identifier: MIT
#include "raw_spu.h"
#include <string.h>
Spu *raw_create(uint8_t *ram,size_t size,SpuStats *stats) { return spu_create(ram,size,NULL,stats); }
SpuStatus raw_tick(Spu *s,unsigned budget) { return s?spu_run(s,budget):SPU_OK; }
// Local store and problem state registers relative to each RawSPU base.
SpuStatus raw_word(Spu *s,uint32_t off,int write,uint32_t *v) {
    if (!s || (off&3)) return SPU_INVALID;
    if (off<SPU_LS) {
        if (write) { s->ls[off/4]=*v; spu_touch(s,off,4); } else *v=s->ls[off/4];
        return SPU_OK;
    }
    if (write) switch (off) {
    case 0x43004: s->proxy.lsa=*v; break;
    case 0x43008: s->proxy.ea=(s->proxy.ea&0xffffffff)|(uint64_t)*v<<32; break;
    case 0x4300c: s->proxy.ea=(s->proxy.ea&~UINT64_C(0xffffffff))|*v; break;
    case 0x43010: s->proxy.size=*v>>16&0x7fff; s->proxy.tag=*v&31; break;
    case 0x43014: { // proxy commands complete before the PPU can look again
        MfcCommand c=s->proxy;
        c.cmd=*v&0xff;
        return spu_proxy(s,&c);
    }
    case 0x43204: break; // query type: every tag is already complete
    case 0x4321c: s->proxy_mask=*v; break;
    case 0x4400c: return spu_mail(s,*v)?SPU_OK:SPU_INVALID;
    case 0x4401c:
        if (*v>1) return SPU_INVALID;
        s->state=*v?SPU_RUNNING:SPU_IDLE;
        s->stop=0;
        break;
    case 0x44034:
        if (s->state==SPU_RUNNING || (*v&~0x3fffdu)) return SPU_INVALID;
        s->pc=*v&SPU_MASK;
        s->interrupts=*v&1;
        break;
    case 0x5400c: spu_signal(s,0,*v); break;
    case 0x5c00c: spu_signal(s,1,*v); break;
    default: return SPU_UNKNOWN;
    } else switch (off) {
    case 0x43004: *v=s->proxy.lsa; break;
    case 0x43014: *v=0; break;            // command accepted
    case 0x43104: *v=0x80000000u|8; break; // proxy queue empty
    case 0x43204: *v=0; break;
    case 0x4321c: *v=s->proxy_mask; break;
    case 0x4322c: *v=s->proxy_mask; break;
    case 0x44004:
        if (!s->out_full) return SPU_INVALID;
        *v=s->out; s->out_full=0; break;
    case 0x44014: *v=s->intr_full<<16|(4-s->in_count)<<8|s->out_full; break;
    case 0x4401c: *v=s->state==SPU_RUNNING; break;
    case 0x44024: *v=s->state==SPU_RUNNING?1:s->state==SPU_HALT?4:s->stop; break;
    case 0x44034: *v=s->pc|s->interrupts; break;
    default: return SPU_UNKNOWN;
    }
    return SPU_OK;
}
