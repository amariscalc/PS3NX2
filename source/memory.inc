// SPDX-License-Identifier: MIT
// Guest user memory: LV2 allocations, containers, shared blocks and a small
// first-fit heap used by the runtime library (malloc family and TLS blocks).
enum { USER_LOW=0x20000000, USER_HIGH=0x40000000, MAPPER_LOW=0x50000000, MAPPER_HIGH=0xb0000000u,
       USER_MEMORY=0x0d500000, ARENA=0x100000 };

static uint32_t user_map(Session *s,uint32_t size,uint32_t align) {
    if (size>USER_MEMORY-s->user_used) return 0;
    uint32_t base=guest_map_reserve(s->map,USER_LOW,USER_HIGH,size,align);
    if (!base || !guest_map_add(s->map,base,size)) return 0;
    s->user_used+=size;
    return base;
}
static void user_unmap(Session *s,uint32_t base,uint32_t size) {
    quiesce(s); // no transfer may still use the region
    if (guest_map_remove(s->map,base)) s->user_used-=size;
    resume(s);
}

// Blocks are kept sorted by address. Neighbouring free blocks merge.
static int heap_insert(Session *s,unsigned at,HeapBlock b) {
    if (s->heap_count==s->heap_capacity) {
        unsigned cap=s->heap_capacity?2*s->heap_capacity:64;
        HeapBlock *list=realloc(s->heap,cap*sizeof *list);
        if (!list) return 0;
        s->heap=list;
        s->heap_capacity=cap;
    }
    memmove(s->heap+at+1,s->heap+at,(s->heap_count-at)*sizeof b);
    s->heap[at]=b;
    ++s->heap_count;
    return 1;
}
static uint32_t heap_alloc(Session *s,uint32_t size,uint32_t align) {
    if (align<16) align=16;
    if ((align&(align-1)) || align>ARENA || size>USER_MEMORY) return 0;
    size=size?(size+15)&~15u:16;
    for (unsigned pass=0;pass<2;pass++) {
        for (unsigned i=0;i<s->heap_count;i++) {
            HeapBlock *b=s->heap+i;
            uint32_t at=(b->base+align-1)&~(align-1),skip=at-b->base;
            if (b->used || skip>b->size || size>b->size-skip) continue;
            HeapBlock whole=*b;
            uint32_t rest=whole.size-skip-size;
            if (rest && !heap_insert(s,i+1,(HeapBlock){at+size,rest,0,0})) return 0;
            s->heap[i]=(HeapBlock){at,size,1,whole.first && !skip};
            if (skip && !heap_insert(s,i,(HeapBlock){whole.base,skip,0,whole.first})) return 0;
            return at;
        }
        uint32_t bytes=(size+align+ARENA-1)&~(uint32_t)(ARENA-1),base=user_map(s,bytes,65536);
        if (!base) return 0;
        unsigned i=0;
        while (i<s->heap_count && s->heap[i].base<base) i++;
        if (!heap_insert(s,i,(HeapBlock){base,bytes,0,1})) { user_unmap(s,base,bytes); return 0; }
    }
    return 0;
}
static int heap_free(Session *s,uint32_t base) {
    unsigned i=0;
    while (i<s->heap_count && s->heap[i].base!=base) i++;
    if (i==s->heap_count || !s->heap[i].used) return 0;
    s->heap[i].used=0;
    // "first" marks the start of a host region, which may not be merged backwards.
    if (i+1<s->heap_count && !s->heap[i+1].used && !s->heap[i+1].first && s->heap[i].base+s->heap[i].size==s->heap[i+1].base) {
        s->heap[i].size+=s->heap[i+1].size;
        memmove(s->heap+i+1,s->heap+i+2,(s->heap_count-i-2)*sizeof *s->heap);
        --s->heap_count;
    }
    if (i && !s->heap[i-1].used && !s->heap[i].first && s->heap[i-1].base+s->heap[i-1].size==base) {
        s->heap[i-1].size+=s->heap[i].size;
        memmove(s->heap+i,s->heap+i+1,(s->heap_count-i-1)*sizeof *s->heap);
        --s->heap_count;
    }
    return 1;
}

static Container *find_container(Session *s,uint32_t id) {
    for (unsigned i=0;i<CONTAINERS;i++) if (id && s->containers[i].id==id) return s->containers+i;
    return NULL;
}
static SharedBlock *find_shared(Session *s,uint32_t id) {
    for (unsigned i=0;i<SHARED;i++) if (id && s->shared[i].id==id) return s->shared+i;
    return NULL;
}
static PpuStatus allocate(Ppu *c,Session *s,uint64_t size,Container *box,uint64_t flags,uint64_t out) {
    uint32_t page=(flags&0xf00)==0x400 || !(flags&0xf00)?0x100000:(flags&0xf00)==0x200?0x10000:0;
    if (!page) return reply(c,E_INVAL);
    if (!size || size%page) return reply(c,E_ALIGN);
    if (!pointer(c,out,4,4)) return PPU_BAD_ADDRESS;
    if (size>USER_MEMORY || (box && size>box->size-box->used)) return reply(c,E_NOMEM);
    // Container memory was charged when the container was created.
    if (box) s->user_used-=(uint32_t)size;
    uint32_t base=user_map(s,(uint32_t)size,page);
    if (!base) { if (box) s->user_used+=(uint32_t)size; return reply(c,E_NOMEM); }
    unsigned i=0;
    while (i<s->allocation_count && s->allocations[i].base) i++;
    if (i==s->allocation_count) {
        Allocation *list=realloc(s->allocations,(i+1)*sizeof *list);
        if (!list) { user_unmap(s,base,(uint32_t)size); return reply(c,E_NOMEM); }
        s->allocations=list;
        ++s->allocation_count;
    }
    s->allocations[i]=(Allocation){base,(uint32_t)size,box?box->id:0};
    if (box) box->used+=(uint32_t)size;
    ppu_write32(c,out,base);
    return reply(c,0);
}
static void block_drop(Session *s,SharedBlock *m) {
    if (m->window) memset(s->window[m->window-1]->state+(((uint32_t)(m->host-s->window[m->window-1]->host))>>16),2,m->size>>16);
    else free(m->host);
    m->host=NULL; m->window=0;
}
// Host memory for a block that appears at base. A block seen nowhere else can still move next to its neighbours.
static int block_place(Session *s,SharedBlock *m,uint32_t base) {
    if (m->host && m->views) return 1;
    unsigned area=base>>28,first=(base&0xfffffff)>>16,n=m->size>>16;
    Window *w=s->window[area];
    if (!w && (w=calloc(1,sizeof *w))) { s->window[area]=w; if (!(w->host=calloc(1,0x10000000))) w->failed=1; }
    if (w && !w->failed && first+n<=4096) {
        uint8_t *at=w->host+((size_t)first<<16); int free_here=1,used=0;
        if (at==m->host) return 1;
        for (unsigned i=0;i<n;i++) { free_here&=!(w->state[first+i]&1); used|=w->state[first+i]; }
        if (free_here) {
            if (m->host) memcpy(at,m->host,m->size); else if (used) memset(at,0,m->size);
            block_drop(s,m);
            memset(w->state+first,1,n); m->host=at; m->window=(int)area+1;
            return 1;
        }
    }
    return m->host || (m->host=calloc(1,m->size));
}
static PpuStatus memory_call(Ppu *c,Session *s) {
    uint64_t *g=c->gpr,a=g[3],b=g[4];
    switch (g[11]) {
    case 348: return allocate(c,s,a,NULL,b,g[5]);
    case 350: {
        Container *box=find_container(s,(uint32_t)b);
        return box?allocate(c,s,a,box,g[5],g[6]):reply(c,E_SRCH);
    }
    case 349:
        for (unsigned i=0;i<s->allocation_count;i++) {
            Allocation *x=s->allocations+i;
            if (!x->base || x->base!=(uint32_t)a) continue;
            Container *box=find_container(s,x->container);
            user_unmap(s,x->base,x->size);
            if (box) { box->used-=x->size; s->user_used+=x->size; }
            x->base=0;
            return reply(c,0);
        }
        return reply(c,E_INVAL);
    case 351: {
        if (!ppu_at(c,(uint32_t)a,1)) return reply(c,E_INVAL);
        if (!pointer(c,b,24,8)) return PPU_BAD_ADDRESS;
        int stack=(uint32_t)a>>28==0xd;
        put64(c,(uint32_t)b,0x40000);
        put64(c,(uint32_t)b+8,stack?8:15);
        ppu_write32(c,b+16,stack?4096:65536);
        ppu_write32(c,b+20,0);
        return reply(c,0);
    }
    case 352:
        if (!pointer(c,a,8,4)) return PPU_BAD_ADDRESS;
        ppu_write32(c,a,USER_MEMORY-s->image_used);
        ppu_write32(c,a+4,USER_MEMORY-s->user_used);
        return reply(c,0);
    case 324: case 341: {
        uint32_t size=(uint32_t)b&~0xfffffu;
        if (!pointer(c,a,4,4)) return PPU_BAD_ADDRESS;
        if (!size || b>USER_MEMORY || size>USER_MEMORY-s->user_used) return reply(c,E_NOMEM);
        for (unsigned i=0;i<CONTAINERS;i++) if (!s->containers[i].id) {
            s->containers[i]=(Container){0x3f000000u+(++s->serial),size,0};
            s->user_used+=size;
            ppu_write32(c,a,s->containers[i].id);
            return reply(c,0);
        }
        return reply(c,E_AGAIN);
    }
    case 325: case 342: case 343: {
        Container *box=find_container(s,(uint32_t)(g[11]==343?b:a));
        if (!box) return reply(c,E_SRCH);
        if (g[11]==343) {
            if (!pointer(c,a,8,4)) return PPU_BAD_ADDRESS;
            ppu_write32(c,a,box->size);
            ppu_write32(c,a+4,box->size-box->used);
        } else {
            if (box->used) return reply(c,E_BUSY);
            s->user_used-=box->size;
            box->id=0;
        }
        return reply(c,0);
    }
    case 330: { // reserve address space in 256 MiB units
        uint64_t align=g[5]?g[5]:0x10000000;
        if (!a || a%0x10000000) return reply(c,E_ALIGN);
        if (align<0x10000000 || (align&(align-1)) || align>0x80000000u) return reply(c,E_ALIGN);
        if (!pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
        for (uint64_t at=MAPPER_LOW;at+a<=MAPPER_HIGH;at+=0x10000000) {
            unsigned first=(unsigned)(at>>28),count=(unsigned)(a>>28),k=0;
            if (at&(align-1)) continue;
            while (k<count && !s->area[first+k]) k++;
            if (k<count) continue;
            for (k=0;k<count;k++) s->area[first+k]=(uint8_t)(first+1);
            ppu_write32(c,g[6],(uint32_t)at);
            return reply(c,0);
        }
        return reply(c,E_NOMEM);
    }
    case 331: {
        unsigned first=(uint32_t)a>>28;
        if ((a&0xfffffff) || s->area[first]!=first+1) return reply(c,E_INVAL);
        for (const GuestRegion *r=s->map->regions;r;r=r->next) if (r->share && s->area[r->base>>28]==first+1) return reply(c,E_BUSY);
        for (unsigned i=first;i<16 && s->area[i]==first+1;i++) s->area[i]=0;
        return reply(c,0);
    }
    case 332: case H_SYS_MMAPPER_ALLOCATE_MEMORY: {
        uint64_t size=g[11]==332?b:a,flags=g[11]==332?g[5]:b,out=g[11]==332?g[6]:g[5];
        uint32_t page=(flags&0xf00)==0x200?0x10000:0x100000;
        if (!size || size%page) return reply(c,E_ALIGN);
        if (!pointer(c,out,4,4)) return PPU_BAD_ADDRESS;
        if (size>USER_MEMORY-s->user_used) return reply(c,E_NOMEM);
        for (unsigned i=0;i<SHARED;i++) if (!s->shared[i].id) {
            s->shared[i]=(SharedBlock){.id=0x08000000u+(++s->serial),.size=(uint32_t)size,.align=page}; // placed when it is mapped
            s->map->committed+=size;
            if (s->map->committed>s->map->peak) s->map->peak=s->map->committed;
            s->user_used+=(uint32_t)size;
            ppu_write32(c,out,s->shared[i].id);
            return reply(c,0);
        }
        return reply(c,E_AGAIN);
    }
    case 329: case H_SYS_MMAPPER_FREE_MEMORY: {
        SharedBlock *m=find_shared(s,(uint32_t)a);
        if (!m) return reply(c,E_SRCH);
        if (m->views) return reply(c,E_BUSY);
        s->user_used-=m->size;
        s->map->committed-=m->size;
        block_drop(s,m);
        *m=(SharedBlock){0};
        return reply(c,0);
    }
    case 334: case 337: case H_SYS_MMAPPER_MAP_MEMORY: {
        SharedBlock *m=find_shared(s,(uint32_t)b);
        uint32_t base=(uint32_t)a;
        if (!m) return reply(c,E_SRCH);
        if (base<MAPPER_LOW || base>=MAPPER_HIGH || !s->area[base>>28]) return reply(c,E_INVAL);
        if (g[11]==337) {
            if (!pointer(c,g[6],4,4)) return PPU_BAD_ADDRESS;
            base=guest_map_reserve(s->map,base,base+0x10000000,m->size,m->align);
            if (!base) return reply(c,E_NOMEM);
        }
        if (base%m->align) return reply(c,E_ALIGN);
        if (!block_place(s,m,base)) return reply(c,E_NOMEM);
        if (!guest_map_view(s->map,base,m->size,m->host,m->id)) return reply(c,ppu_at(c,base,1)?E_BUSY:E_NOMEM);
        ++m->views;
        if (g[11]==337) ppu_write32(c,g[6],base);
        return reply(c,0);
    }
    case 335: case H_SYS_MMAPPER_UNMAP_MEMORY:
        for (const GuestRegion *r=s->map->regions;r;r=r->next) if (r->share && r->base==(uint32_t)a) {
            SharedBlock *m=find_shared(s,r->share);
            if (!pointer(c,b,4,4)) return PPU_BAD_ADDRESS;
            quiesce(s); guest_map_remove(s->map,(uint32_t)a); resume(s);
            if (m) { --m->views; ppu_write32(c,b,m->id); }
            return reply(c,0);
        }
        return reply(c,E_INVAL);
    default: return PPU_UNSUPPORTED;
    }
}
