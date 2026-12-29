// SPDX-License-Identifier: MIT
// NV4097 immediate triangles. The supported VP writes position and diffuse
// color with MOV instructions. FP MOV consumes interpolated diffuse color.
static int vertex_shader(Geometry *g,Vertex *out) {
    unsigned written=0;
    for (unsigned pc=g->start*4;pc+3<g->loaded;pc+=4) {
        const uint32_t *p=g->vp+pc;
        unsigned in=(p[1]>>8)&15, dst=(p[3]>>2)&31;
        unsigned src=((p[1]&255)<<9)|(p[2]>>23);
        if ((p[0]&0x7fe06000)!=0x40000000 || (p[1]>>22)!=1 ||
            (src&255)!=2 || (src>>16) || dst>1 || ((p[3]>>13)&15)!=15)
            return 0;
        for (unsigned j=0;j<4;j++) {
            float x=g->attr[in][(src>>(14-2*j))&3];
            if (!isfinite(x)) return 0;
            (dst?out->color:out->pos)[j]=x;
        }
        written|=1u<<dst;
        if (p[3]&1) return written==3;
    }
    return 0;
}
static int fragment_shader(Ppu *cpu,Geometry *g,unsigned channels[4]) {
    if ((g->fp&3)!=1 || g->fp-1>VRAM-16) return 0;
    uint32_t w[4];
    for (unsigned i=0;i<4;i++) {
        uint32_t v;
        if (ppu_read32(cpu,VIDEO+g->fp-1+4*i,&v)) return 0;
        w[i]=(v<<16)|(v>>16);
    }
    // MOV R0, COL0; full RGBA mask, unconditional, end of program.
    if (w[0]!=0x01003e01 || (w[1]&0xe01e01ff)!=0x001c0001 || w[2] || w[3]) return 0;
    for (unsigned i=0;i<4;i++) channels[i]=(w[1]>>(9+2*i))&3;
    return 1;
}
static double edge(const Vertex *a,const Vertex *b,double x,double y) {
    return (b->pos[0]-a->pos[0])*(y-a->pos[1])-(b->pos[1]-a->pos[1])*(x-a->pos[0]);
}
static int valid_depth(const Geometry *g,unsigned w,unsigned h) {
    return !(g->zbase&3) && !(g->zpitch&3) && g->zpitch>=w*4 &&
           (uint64_t)g->zbase+(uint64_t)(h-1)*g->zpitch+w*4<=VRAM;
}
static int depth_pass(unsigned fn,unsigned a,unsigned b) {
    switch (fn) {
    case 0x200: return 0;
    case 0x201: return a<b;
    case 0x202: return a==b;
    case 0x203: return a<=b;
    case 0x204: return a>b;
    case 0x205: return a!=b;
    case 0x206: return a>=b;
    default: return 1;
    }
}
static PpuStatus triangle(Ppu *cpu,Session *s,unsigned id) {
    Geometry *g=&s->geo;
    Vertex *v=g->vertices;
    unsigned ch[4],w=s->buffers[id].width,h=s->buffers[id].height;
    if (s->offset!=s->buffers[id].offset || s->pitch!=s->buffers[id].pitch ||
        s->clip[0]!=(w<<16) || s->clip[1]!=(h<<16) || !fragment_shader(cpu,g,ch))
        return PPU_UNSUPPORTED;
    if (g->ztest && (!valid_depth(g,w,h) || !g->zfunc)) return PPU_BAD_ADDRESS;
    unsigned l=s->scissor[0]&65535,t=s->scissor[1]&65535;
    unsigned r=l+(s->scissor[0]>>16),b=t+(s->scissor[1]>>16);
    if (r>w) r=w;
    if (b>h) b=h;
    for (unsigned i=0;i<3;i++) {
        double *p=v[i].pos;
        if (p[3]<1e-8 || p[3]>1e8 || p[2]<0 || p[2]>p[3] ||
            p[0]<-p[3] || p[0]>p[3] || p[1]<-p[3] || p[1]>p[3]) return PPU_UNSUPPORTED;
        p[0]=(1+p[0]/p[3])*w*.5;
        p[1]=(1-p[1]/p[3])*h*.5;
    }
    double area=edge(v,v+1,v[2].pos[0],v[2].pos[1]);
    if (area==0 || l>=r || t>=b) return PPU_OK;
    if ((r-l)*(b-t)>64000000u-s->pixels) return PPU_BUDGET;
    s->pixels+=(r-l)*(b-t);
    ++s->report->triangles;
    for (unsigned y=t;y<b;y++) for (unsigned x=l;x<r;x++) {
        double a[3],sum=0;
        unsigned i=0;
        for (;i<3;i++) {
            double e=edge(v+(i+1)%3,v+(i+2)%3,x+.5,y+.5);
            if ((area>0 && e<0) || (area<0 && e>0)) break;
            a[i]=e/v[i].pos[3];
            sum+=a[i];
        }
        if (i<3 || !sum) continue;
        if (g->ztest) {
            double z=0;
            for (i=0;i<3;i++) z+=a[i]*v[i].pos[2]/area;
            unsigned depth=z<=0?0:z>=1?0xffffff:(unsigned)(z*16777215+.5);
            uint8_t *p=cpu->memory+VIDEO+g->zbase+y*g->zpitch+4*x;
            unsigned old=((unsigned)p[0]<<16)|((unsigned)p[1]<<8)|p[2];
            if (!depth_pass(g->zfunc,depth,old)) continue;
            if (g->zwrite) { p[0]=depth>>16; p[1]=depth>>8; p[2]=depth; }
        }
        uint8_t *pixel=cpu->memory+VIDEO+s->offset+y*s->pitch+4*x;
        for (unsigned j=0;j<4;j++) {
            double c=0;
            for (i=0;i<3;i++) c+=a[i]*v[i].color[ch[j]];
            c/=sum;
            pixel[(j+1)%4]=c>=1?255:c<=0?0:(uint8_t)(255*c+.5);
        }
        ++s->report->fragments;
    }
    return PPU_OK;
}
static PpuStatus geometry(Ppu *c,Session *s,unsigned id,unsigned m,uint32_t value) {
    Geometry *g=&s->geo;
    switch (m) {
    case 0x214: g->zbase=value; return PPU_OK;
    case 0x22c: g->zpitch=value; return PPU_OK;
    case 0xa6c:
        if (value<0x200 || value>0x207) return PPU_UNSUPPORTED;
        g->zfunc=value; return PPU_OK;
    case 0xa70: g->zwrite=value!=0; return PPU_OK;
    case 0xa74: g->ztest=value!=0; return PPU_OK;
    case 0x1d8c: g->zclear=value; return PPU_OK;
    }
    if (m==0x1e9c && value<16) { g->loaded=value*4; return PPU_OK; }
    if (m==0x1ea0 && value<16) { g->start=value; return PPU_OK; }
    if (m>=0xb80 && m<0xc80 && g->loaded<64) { g->vp[g->loaded++]=value; return PPU_OK; }
    if (m==0x8e4) { g->fp=value; return PPU_OK; }
    if (m==0x1808) {
        if (value==5 && !g->drawing) g->drawing=1;
        else if (!value && g->drawing && !g->count) g->drawing=0;
        else return PPU_UNSUPPORTED;
        return PPU_OK;
    }
    if (m<0x1c00 || m>=0x1d00 || !g->drawing) return PPU_UNSUPPORTED;
    unsigned attr=(m-0x1c00)/16, component=(m>>2)&3;
    memcpy(&g->attr[attr][component],&value,4);
    if (!attr && component==3) {
        if (!vertex_shader(g,&g->vertices[g->count])) return PPU_UNSUPPORTED;
        if (++g->count==3) { g->count=0; return triangle(c,s,id); }
    }
    return PPU_OK;
}
