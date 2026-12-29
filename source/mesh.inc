// SPDX-License-Identifier: MIT
// Homogeneous clipping precedes perspective division and interpolation.
static double distance_to_plane(const Vertex *v,unsigned plane) {
    const double *p=v->pos;
    switch (plane) {
    case 0: return p[3]+p[0];
    case 1: return p[3]-p[0];
    case 2: return p[3]+p[1];
    case 3: return p[3]-p[1];
    case 4: return p[2];
    default: return p[3]-p[2];
    }
}
static Vertex intersection(const Vertex *a,const Vertex *b,double t) {
    Vertex v;
    for (unsigned j=0;j<4;j++) {
        v.pos[j]=(1-t)*a->pos[j]+t*b->pos[j];
        v.uv[j]=(1-t)*a->uv[j]+t*b->uv[j];
        v.color[j]=(1-t)*a->color[j]+t*b->color[j];
    }
    return v;
}
static PpuStatus clip_triangle(Ppu *cpu,Session *s,unsigned id,unsigned a0,unsigned a1,unsigned a2) {
    Geometry *g=&s->geo;
    Vertex poly[2][12];
    unsigned n=3,changed=0;
    poly[0][0]=g->assembly[a0];
    poly[0][1]=g->assembly[a1];
    poly[0][2]=g->assembly[a2];
    for (unsigned plane=0;plane<6 && n;plane++) {
        Vertex *src=poly[plane&1],*dst=poly[1-(plane&1)];
        unsigned used=0;
        for (unsigned i=0;i<n;i++) {
            Vertex *a=src+(i+n-1)%n,*b=src+i;
            double da=distance_to_plane(a,plane),db=distance_to_plane(b,plane);
            if ((da<0)!=(db<0)) {
                if (used==12) return PPU_UNSUPPORTED;
                dst[used++]=intersection(a,b,da/(da-db));
            }
            if (db>=0) {
                if (used==12) return PPU_UNSUPPORTED;
                dst[used++]=*b;
            } else changed=1;
        }
        n=used;
    }
    s->report->clipped+=changed;
    for (unsigned j=1;j+1<n;j++) {
        g->vertices[0]=poly[0][0];
        g->vertices[1]=poly[0][j];
        g->vertices[2]=poly[0][j+1];
        PpuStatus rc=triangle(cpu,s,id);
        if (rc!=PPU_OK) return rc;
    }
    return PPU_OK;
}
// Keep the original stream intact while clipping may generate several triangles.
static PpuStatus emit_vertex(Ppu *cpu,Session *s,unsigned id) {
    Geometry *g=&s->geo;
    if (++s->report->vertices>262144 && !s->unbounded) return PPU_BUDGET;
    if (!vertex_shader(g,g->assembly+g->count)) return PPU_UNSUPPORTED;
    if (++g->count<(g->drawing==8?4u:3u)) return PPU_OK;
    PpuStatus rc=clip_triangle(cpu,s,id,g->odd,1-g->odd,2);
    if (rc!=PPU_OK) return rc;
    if (g->drawing==6 || g->drawing==7) {
        if (g->drawing==6) {
            g->assembly[0]=g->assembly[1];
            g->odd^=1;
        }
        g->assembly[1]=g->assembly[2];
        g->count=2;
    } else {
        g->count=0;
        if (g->drawing==8) return clip_triangle(cpu,s,id,0,2,3);
    }
    return PPU_OK;
}
static uint32_t mesh_word(const uint8_t *p) {
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static PpuStatus draw_arrays(Ppu *cpu,Session *s,unsigned id,uint32_t range,int indexed) {
    Geometry *g=&s->geo;
    if (!g->drawing || !(g->formats[0]&0xf0)) return PPU_UNSUPPORTED;
    unsigned first=range&0xffffff,count=(range>>24)+1;
    for (unsigned i=0;i<count;i++) {
        uint64_t index=first+i;
        if (indexed) {
            unsigned size=g->dma&16?2:4;
            const uint8_t *p=rsx_data(cpu,s,g->dma&1,g->indices+index*size,size);
            if (!p) return PPU_BAD_ADDRESS;
            index=size==2?((unsigned)p[0]<<8)|p[1]:mesh_word(p);
            ++s->report->indices;
            if (g->restart_enabled && index==g->restart_index) {
                g->count=g->odd=0;
                continue;
            }
        }
        index+=g->index_base;
        for (unsigned k=0;k<16;k++) {
            unsigned fmt=g->formats[k],n=(fmt>>4)&15,type=fmt&15;
            if (!n) continue;
            if (n>4 || (type!=2 && type!=4) || (fmt>>16)>1) return PPU_UNSUPPORTED;
            unsigned bytes=type==2?4*n:n,step=(fmt>>8)&255;
            unsigned base=g->offsets[k];
            uint64_t offset=index*step+g->base+(base&0x7fffffffu);
            const uint8_t *p=rsx_data(cpu,s,base>>31,offset,bytes);
            if (!p) return PPU_BAD_ADDRESS;
            float *v=g->attr[k];
            v[0]=v[1]=v[2]=0;
            v[3]=1;
            for (unsigned j=0;j<n;j++) {
                if (type==4) v[j]=p[j]/255.f;
                else {
                    uint32_t bits=mesh_word(p+4*j);
                    memcpy(v+j,&bits,4);
                }
            }
        }
        PpuStatus rc=emit_vertex(cpu,s,id);
        if (rc!=PPU_OK) return rc;
    }
    return PPU_OK;
}
