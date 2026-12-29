// SPDX-License-Identifier: MIT
// Synchronous scanout. Process the guest command stream before each flip.
static PpuStatus display_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr;
    GuestReport *r=s->report;
    uint64_t a=g[3],b=g[4];
    switch (g[11]) {
    case PAD_INIT:
        if (!a || a>7 || s->pad_ready) return PPU_UNSUPPORTED;
        s->pad_ready=(unsigned)a;
        return reply(c,0);
    case PAD_END:
        if (!s->pad_ready) return PPU_UNSUPPORTED;
        s->pad_ready=0;
        return reply(c,0);
    case PAD_INFO2:
        if (!s->pad_ready) return reply(c,0x80121104u);
        if (!pointer(c,a,124,4)) return PPU_BAD_ADDRESS;
        memset(ppu_at(c,a,124),0,124);
        ppu_write32(c,a,s->pad_ready);
        ppu_write32(c,a+4,1);
        ppu_write32(c,a+12,1);
        ppu_write32(c,a+68,1);
        return reply(c,0);
    case PAD_READ: {
        if (!s->pad_ready) return reply(c,0x80121104u);
        if (a>=127) return reply(c,0x80121102u);
        if (a) return reply(c,0x80121107u); // one controller, port zero
        if (!pointer(c,b,132,4)) return PPU_BAD_ADDRESS;
        uint16_t keys=s->io && s->io->buttons?s->io->buttons(s->io->user):0;
        memset(ppu_at(c,b,132),0,132);
        ppu_write32(c,b,8);
        ppu_write32(c,b+4,0x0074);
        ppu_write32(c,b+8,((uint32_t)(keys>>8)<<16)|(keys&255));
        uint32_t axes=s->io && s->io->sticks?s->io->sticks(s->io->user):0x80808080u;
        ppu_write32(c,b+12,(axes>>8&0xff0000)|(axes>>16&255));
        ppu_write32(c,b+16,(axes<<8&0xff0000)|(axes&255));
        ++r->polls;
        return reply(c,0);
    }
    case GCM_INIT:
        if (s->io_size || b<4096 || b>g[5] || !g[6] || (g[6]&4095)) return PPU_UNSUPPORTED;
        if (!pointer(c,a,4,4) || !pointer(c,g[6],g[5],4096)) return PPU_BAD_ADDRESS;
        // Local memory is committed only by programs that draw.
        s->vram=guest_map_add(s->map,VIDEO,VRAM);
        if (!s->vram || !guest_map_add(s->map,CONTEXT,65536)) return reply(c,0x802100ffu);
        s->io_base=(uint32_t)g[6];
        s->io_size=(uint32_t)g[5];
        s->cmd_size=(uint32_t)b;
        s->cursor=s->io_base;
        ppu_write32(c,CONTEXT,s->io_base);
        ppu_write32(c,CONTEXT+4,s->io_base+(uint32_t)b-4);
        ppu_write32(c,CONTEXT+8,s->io_base);
        ppu_write32(c,CONTEXT+12,0);
        ppu_write32(c,a,CONTEXT);
        return reply(c,0);
    }
    if (!s->io_size) return PPU_UNSUPPORTED;
    switch (g[11]) {
    case GCM_TO_OFFSET:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        if (a>=VIDEO && a<VIDEO+VRAM) ppu_write32(c,b,a-VIDEO);
        else if (a>=s->io_base && a<s->io_base+s->io_size) ppu_write32(c,b,a-s->io_base);
        else return reply(c,0x802100ffu);
        return reply(c,0);
    case GCM_TO_ADDRESS:
        if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
        if (a>=s->io_size) return reply(c,0x802100ffu);
        ppu_write32(c,b,s->io_base+a);
        return reply(c,0);
    case GCM_CURRENT:
        if (!pointer(c,a,1,1)) return PPU_BAD_ADDRESS;
        *ppu_at(c,a,1)=(uint8_t)s->current_display;
        return reply(c,0);
    case GCM_CONFIG: {
        if (!pointer(c,a,24,4)) return PPU_BAD_ADDRESS;
        const uint32_t words[]={VIDEO,s->io_base,VRAM,s->io_size,650000000,500000000};
        for (unsigned i=0;i<6;i++) ppu_write32(c,a+4*i,words[i]);
        return reply(c,0);
    }
    case GCM_BUFFER:
        if (a>=8 || !g[6] || g[6]>1920 || !g[7] || g[7]>1080 ||
            g[5]<4*g[6] || g[5]>VRAM || ((b|g[5])&3) || b>=VRAM ||
            (g[7]-1)*g[5]+4*g[6]>VRAM-b) return PPU_BAD_ADDRESS;
        s->buffers[a].offset=(uint32_t)b;
        s->buffers[a].pitch=(uint32_t)g[5];
        s->buffers[a].width=(uint32_t)g[6];
        s->buffers[a].height=(uint32_t)g[7];
        return reply(c,0);
    case GCM_MODE:
        return a==1 || a==2 ? reply(c,0):PPU_UNSUPPORTED;
    case GCM_STATUS: return reply(c,s->flip_status);
    case GCM_RESET: s->flip_status=1; return reply(c,0);
    case GCM_WAIT: return reply(c,0);
    case GCM_FLIP: {
        uint32_t current;
        if (a!=CONTEXT || b>=8 || !s->buffers[b].width ||
            ppu_read32(c,CONTEXT+8,&current)) return PPU_UNSUPPORTED;
        if (!s->unbounded && r->frames>=600) return PPU_BUDGET;
        PpuStatus rc=rsx_submit(c,s,(unsigned)b,current);
        if (rc!=PPU_OK) return rc;
        r->width=s->buffers[b].width;
        r->height=s->buffers[b].height;
        if (s->io && s->io->present &&
            !s->io->present(s->io->user,s->vram+s->buffers[b].offset,
                            r->width,r->height,s->buffers[b].pitch)) { r->cancelled=1; return PPU_STOP; }
        s->current_display=(unsigned)b;
        ++r->frames;
        s->flip_status=0;
        return reply(c,0);
    }
    default: return PPU_UNSUPPORTED;
    }
}
