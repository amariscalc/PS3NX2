// SPDX-License-Identifier: MIT
// Incrementing/non-incrementing NV4097 packets on subchannel zero.
// Only local color A, full color masks and linear 32-bit display surfaces.
static PpuStatus rsx_method(Ppu *cpu,Session *s,unsigned id,uint32_t method,uint32_t v) {
    switch (method) {
    case 0x100: return PPU_OK;
    case 0x200: s->clip[0]=v; return PPU_OK;
    case 0x204: s->clip[1]=v; return PPU_OK;
    case 0x20c: s->pitch=v; return PPU_OK;
    case 0x210: s->offset=v; return PPU_OK;
    case 0x8c0: s->scissor[0]=v; return PPU_OK;
    case 0x8c4: s->scissor[1]=v; return PPU_OK;
    case 0x1d90: s->color=v; return PPU_OK;
    case 0x1d94: break;
    default: return geometry(cpu,s,id,method,v);
    }
    if ((v!=0xf0 && v!=1) || s->pitch!=s->buffers[id].pitch ||
        s->offset!=s->buffers[id].offset) return PPU_UNSUPPORTED;
    unsigned dim[]={s->buffers[id].width,s->buffers[id].height};
    unsigned lo[2],hi[2];
    for (unsigned i=0;i<2;++i) {
        if ((s->clip[i]&65535) || (s->clip[i]>>16)!=dim[i]) return PPU_UNSUPPORTED;
        lo[i]=s->scissor[i]&65535;
        hi[i]=lo[i]+(s->scissor[i]>>16);
        if (hi[i]>dim[i]) hi[i]=dim[i];
        if (lo[i]>=hi[i]) return PPU_OK;
    }
    unsigned area=(hi[0]-lo[0])*(hi[1]-lo[1]);
    if (!s->unbounded && area>64000000u-s->pixels) return PPU_BUDGET;
    s->pixels+=area;
    if (v==1) {
        Geometry *g=&s->geo;
        if (!valid_depth(g,dim[0],dim[1])) return PPU_BAD_ADDRESS;
        for (unsigned y=lo[1];y<hi[1];y++) for (unsigned x=lo[0];x<hi[0];x++) {
            uint8_t *p=s->vram+g->zbase+y*g->zpitch+x*4;
            p[0]=g->zclear>>24; p[1]=g->zclear>>16; p[2]=g->zclear>>8;
        }
        ++s->report->clears;
        return PPU_OK;
    }
    // The matching display buffer was bounds checked at registration.
    for (unsigned y=lo[1];y<hi[1];++y) {
        uint8_t *p=s->vram+s->offset+y*s->pitch+4*lo[0];
        for (unsigned x=lo[0];x<hi[0];++x,p+=4) {
            p[0]=(uint8_t)(s->color>>24); p[1]=(uint8_t)(s->color>>16);
            p[2]=(uint8_t)(s->color>>8); p[3]=(uint8_t)s->color;
        }
    }
    ++s->report->clears;
    return PPU_OK;
}

static PpuStatus rsx_submit(Ppu *c,Session *s,unsigned id,uint32_t end) {
    uint32_t pos=s->cursor;
    if ((end&3) || end<pos || end>s->io_base+s->cmd_size) return PPU_BAD_ADDRESS;
    while (pos<end) {
        uint32_t header;
        if (ppu_read32(c,pos,&header)) return PPU_BAD_ADDRESS;
        pos+=4;
        if (++s->words>262144 && !s->unbounded) return PPU_BUDGET;
        if (!header) continue;
        if (header&0xa003e003u) return PPU_UNSUPPORTED;
        unsigned count=(header>>18)&2047, method=header&0x1ffc;
        if (!count || count>(end-pos)/4) return PPU_BAD_ADDRESS;
        if (!s->unbounded && count>262144-s->words) return PPU_BUDGET;
        s->words+=count;
        for (unsigned i=0;i<count;++i,pos+=4) {
            uint32_t v;
            if (ppu_read32(c,pos,&v)) return PPU_BAD_ADDRESS;
            s->report->last_method=method;
            PpuStatus rc=rsx_method(c,s,id,method,v);
            if (rc!=PPU_OK) return rc;
            ++s->report->methods;
            if (!(header&0x40000000u)) method+=4;
        }
    }
    if (s->geo.drawing) return PPU_UNSUPPORTED;
    s->cursor=end;
    return PPU_OK;
}
