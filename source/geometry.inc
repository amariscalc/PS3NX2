// SPDX-License-Identifier: MIT
#include "texture.inc"
#include "blend.inc"

// Vertex program inputs, constants and temporary registers are scoped to one vertex.
typedef struct { double r[32][4]; unsigned valid[32]; } VertexTemps;
static int vector_source(Geometry *g,const VertexTemps *temps,unsigned src,unsigned in,
                         unsigned index,unsigned absolute,double out[4]) {
    unsigned type=src&3,reg=(src>>2)&63;
    for (unsigned j=0;j<4;j++) {
        unsigned ch=(src>>(14-2*j))&3;
        double x;
        if (type==2) x=g->attr[in][ch];
        else if (type==3 && index<32) x=g->constants[index][ch];
        else if (type==1 && reg<32 && (temps->valid[reg]&(8>>ch))) x=temps->r[reg][ch];
        else return 0;
        if (!isfinite(x)) return 0;
        if (absolute) x=fabs(x);
        out[j]=(src&65536)?-x:x;
    }
    return 1;
}
static int vector_op(unsigned op,double a[4],const double b[4],const double c[4]) {
    if (op>=5 && op<=7) {
        double dot=op==6?b[3]:0;
        for (unsigned j=0;j<(op==7?4u:3u);j++) dot+=a[j]*b[j];
        for (unsigned j=0;j<4;j++) a[j]=dot;
        return 1;
    }
    for (unsigned j=0;j<4;j++) {
        double x=a[j],y=b[j];
        switch (op) {
        case 1: break;
        case 2: a[j]=x*y; break;
        case 3: a[j]=x+c[j]; break;
        case 4: a[j]=x*y+c[j]; break;
        case 8: a[j]=j==0?1:j==1?x*y:j==2?x:y; break;
        case 9: a[j]=x<y?x:y; break;
        case 10: a[j]=x>y?x:y; break;
        case 11: a[j]=x<y; break;
        case 12: a[j]=x>=y; break;
        case 14: case 15: {
            double whole=x;
            if (fabs(x)<0x1p52) {
                whole=(double)(int64_t)x;
                if (whole>x) whole-=1;
            }
            a[j]=op==14?x-whole:whole;
            break;
        }
        case 16: a[j]=x==y; break;
        case 17: a[j]=0; break;
        case 18: a[j]=x>y; break;
        case 19: a[j]=x<=y; break;
        case 20: a[j]=x!=y; break;
        case 21: a[j]=1; break;
        case 22: a[j]=(x>0)-(x<0); break;
        default: return 0;
        }
    }
    return 1;
}
static int vertex_shader(Geometry *g,Vertex *out) {
    unsigned masks[8]={0};
    VertexTemps temps;
    memset(temps.valid,0,sizeof temps.valid);
    memset(out,0,sizeof *out);
    for (unsigned pc=g->start*4;pc+3<g->loaded;pc+=4) {
        const uint32_t *p=g->vp+pc;
        unsigned in=(p[1]>>8)&15,dst=(p[3]>>2)&31,idx=(p[1]>>12)&1023;
        unsigned src=((p[1]&255)<<9)|(p[2]>>23),op=p[1]>>22,mask=(p[3]>>13)&15;
        unsigned tmp=(p[0]>>15)&63,result=p[0]&(1u<<30);
        if ((p[0]&0x3b006000) || (result && dst!=0 && dst!=1 && dst!=7) ||
            (tmp>=32 && tmp!=63) || (!result && tmp==63)) return 0;
        double a[4]={0},b[4]={0},c[4]={0};
        if (op!=17 && op!=21 && !vector_source(g,&temps,src,in,idx,p[0]&(1<<21),a)) return 0;
        if ((op==2 || (op>=4 && op<=12) || op==16 || (op>=18 && op<=20)) &&
            !vector_source(g,&temps,(p[2]>>6)&0x1ffff,in,idx,p[0]&(1<<22),b)) return 0;
        if ((op==3 || op==4) &&
            !vector_source(g,&temps,((p[2]&63)<<11)|(p[3]>>21),in,idx,p[0]&(1<<23),c)) return 0;
        if (!vector_op(op,a,b,c)) return 0;
        double *d=dst==0?out->pos:dst==1?out->color:out->uv;
        for (unsigned j=0;j<4;j++) if (mask&(8>>j)) {
            double v=a[j];
            if (!isfinite(v)) return 0;
            if (p[0]&(1<<26)) v=v<0?0:v>1?1:v;
            if (result) d[j]=v;
            if (tmp<32) temps.r[tmp][j]=v;
        }
        if (tmp<32) temps.valid[tmp]|=mask;
        if (result) masks[dst]|=mask;
        if (p[3]&1) {
            g->has_uv=(masks[7]&12)==12;
            g->has_color=masks[1]==15;
            return masks[0]==15 && (g->has_color || g->has_uv);
        }
    }
    return 0;
}
static int fragment_shader(Ppu *cpu,Session *s,Geometry *g,unsigned channels[4]) {
    if ((g->fp&3)!=1 || g->fp-1>VRAM-16) return 0;
    uint32_t w[4];
    for (unsigned i=0;i<4;i++) {
        uint32_t v;
        if (ppu_read32(cpu,(VIDEO+s->extra)+g->fp-1+4*i,&v)) return 0;
        w[i]=(v<<16)|(v>>16);
    }
    // MOV R0, COL0; full RGBA mask, unconditional, end of program.
    g->textured=w[0]==0x17009e01; // TEX R0, TEX0, texture unit 0
    if (g->textured ? !g->has_uv : (!g->has_color || w[0]!=0x01003e01)) return 0;
    if ((w[1]&0xe01e01ff)!=0x001c0001 || w[2] || w[3]) return 0;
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
        s->clip[0]!=(w<<16) || s->clip[1]!=(h<<16) || !fragment_shader(cpu,s,g,ch))
        return PPU_UNSUPPORTED;
    Sampler tex={0};
    if (g->textured) {
        PpuStatus rc=sampler(cpu,s,&tex);
        if (rc!=PPU_OK) return rc;
        for (unsigned i=0;i<3;i++) for (unsigned k=0;k<2;k++)
            if (fabs(v[i].uv[ch[k]])>65536) return PPU_UNSUPPORTED;
    }
    if (g->ztest && (!valid_depth(g,w,h) || !g->zfunc)) return PPU_BAD_ADDRESS;
    unsigned l=s->scissor[0]&65535,t=s->scissor[1]&65535;
    unsigned r=l+(s->scissor[0]>>16),b=t+(s->scissor[1]>>16);
    if (r>w) r=w;
    if (b>h) b=h;
    for (unsigned i=0;i<3;i++) {
        double *p=v[i].pos;
        if (p[3]<1e-8) return PPU_OK;
        if (p[3]>1e8) return PPU_UNSUPPORTED;
        for (unsigned j=0;j<2;j++)
            p[j]=p[j]<-p[3]?-p[3]:p[j]>p[3]?p[3]:p[j];
        p[0]=(1+p[0]/p[3])*w*.5;
        p[1]=(1-p[1]/p[3])*h*.5;
    }
    // Restrict work to the triangle bounds before testing edges.
    unsigned minx=w,miny=h,maxx=0,maxy=0;
    for (unsigned i=0;i<3;i++) {
        unsigned x=(unsigned)v[i].pos[0],y=(unsigned)v[i].pos[1];
        if (x<minx) minx=x;
        if (x>=maxx) maxx=x+1;
        if (y<miny) miny=y;
        if (y>=maxy) maxy=y+1;
    }
    if (minx>l) l=minx;
    if (maxx<r) r=maxx;
    if (miny>t) t=miny;
    if (maxy<b) b=maxy;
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
            uint8_t *p=cpu->memory+(VIDEO+s->extra)+g->zbase+y*g->zpitch+4*x;
            unsigned old=((unsigned)p[0]<<16)|((unsigned)p[1]<<8)|p[2];
            if (!depth_pass(g->zfunc,depth,old)) continue;
            if (g->zwrite) { p[0]=depth>>16; p[1]=depth>>8; p[2]=depth; }
        }
        uint8_t *pixel=cpu->memory+(VIDEO+s->extra)+s->offset+y*s->pitch+4*x;
        uint8_t result[4];
        if (g->textured) {
            double uv[2]={0};
            for (unsigned k=0;k<2;k++) for (i=0;i<3;i++) uv[k]+=a[i]*v[i].uv[ch[k]];
            sample_texture(&tex,uv[0]/sum,uv[1]/sum,result);
            ++s->report->texels;
        } else for (unsigned j=0;j<4;j++) {
            double c=0;
            for (i=0;i<3;i++) c+=a[i]*v[i].color[ch[j]];
            c/=sum;
            result[(j+1)%4]=c>=1?255:c<=0?0:(uint8_t)(255*c+.5);
        }
        write_color(g,pixel,result);
        ++s->report->fragments;
    }
    return PPU_OK;
}
#include "mesh.inc"
static PpuStatus geometry(Ppu *c,Session *s,unsigned id,unsigned m,uint32_t value) {
    Geometry *g=&s->geo;
    if (m>=0x1680 && m<0x16c0) { g->offsets[(m-0x1680)/4]=value; return PPU_OK; }
    if (m>=0x1740 && m<0x1780) { g->formats[(m-0x1740)/4]=value; return PPU_OK; }
    if (m>=0x1a00 && m<0x1a20) { g->tex[(m-0x1a00)/4]=value; return PPU_OK; }
    if (m>=0x1f00 && m<0x1f80 && g->constant<128) {
        memcpy(&g->constants[g->constant/4][g->constant%4],&value,4);
        ++g->constant;
        return PPU_OK;
    }
    switch (m) {
    case 0x310: g->blend=value!=0; return PPU_OK;
    case 0x314: case 0x318:
        if (!valid_factor(value&65535) || !valid_factor(value>>16)) return PPU_UNSUPPORTED;
        if (m==0x314) g->sf=value;
        else g->df=value;
        return PPU_OK;
    case 0x320: return value==0x80068006u?PPU_OK:PPU_UNSUPPORTED;
    case 0x324: g->mask=value; return PPU_OK;
    case 0x1efc:
        if (value>=32) return PPU_UNSUPPORTED;
        g->constant=value*4; return PPU_OK;
    case 0x1738: g->base=value; return PPU_OK;
    case 0x173c: g->index_base=value; return PPU_OK;
    case 0x1814: return draw_arrays(c,s,id,value,0);
    case 0x181c: g->indices=value; return PPU_OK;
    case 0x1820:
        if (value&~17u) return PPU_UNSUPPORTED;
        g->dma=value; return PPU_OK;
    case 0x1824: return draw_arrays(c,s,id,value,1);
    case 0x1840: g->tex_pitch=value; return PPU_OK;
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
    if (m==0x1dac && value<=1) { g->restart_enabled=value; return PPU_OK; }
    if (m==0x1db0) { g->restart_index=value; return PPU_OK; }
    if (m==0x1808) {
        if (value>=5 && value<=8 && !g->drawing) g->drawing=value;
        else if (!value && g->drawing && (!g->count || g->drawing==6 || g->drawing==7))
            g->drawing=g->count=g->odd=0;
        else return PPU_UNSUPPORTED;
        return PPU_OK;
    }
    if (m<0x1c00 || m>=0x1d00 || !g->drawing) return PPU_UNSUPPORTED;
    unsigned attr=(m-0x1c00)/16, component=(m>>2)&3;
    memcpy(&g->attr[attr][component],&value,4);
    if (!attr && component==3) return emit_vertex(c,s,id);
    return PPU_OK;
}
