// SPDX-License-Identifier: MIT
#include "guest_map.h"
#include <stdlib.h>

GuestMap *guest_map_create(void) {
    GuestMap *m=calloc(1,sizeof *m);
    if (!m) return NULL;
    m->code=calloc(CODE_PAGES,1);
    m->version=calloc(CODE_PAGES,sizeof *m->version);
    if (!m->code || !m->version) { guest_map_destroy(m); return NULL; }
    return m;
}
void guest_map_destroy(GuestMap *m) {
    if (!m) return;
    for (GuestRegion *r=m->regions,*next;r;r=next) {
        next=r->next;
        if (!r->share) free(r->host);
        free(r);
    }
    free(m->code);
    free(m->version);
    free(m);
}
static GuestRegion *place(GuestMap *m,uint32_t base,uint32_t size,uint8_t *host) {
    if (!size || ((base|size)&65535) || (uint64_t)base+size>UINT64_C(0x100000000)) return NULL;
    unsigned first=base>>16,count=size>>16;
    for (unsigned i=0;i<count;i++) if (m->page[first+i]) return NULL;
    GuestRegion *r=calloc(1,sizeof *r);
    if (!r) return NULL;
    r->host=host?host:calloc(1,size);
    if (!r->host) { free(r); return NULL; }
    r->base=base;
    r->size=size;
    r->next=m->regions;
    m->regions=r;
    for (unsigned i=0;i<count;i++) m->page[first+i]=r->host+(size_t)i*65536;
    return r;
}
uint8_t *guest_map_add(GuestMap *m,uint32_t base,uint32_t size) {
    GuestRegion *r=place(m,base,size,NULL);
    if (!r) return NULL;
    m->committed+=size;
    if (m->committed>m->peak) m->peak=m->committed;
    return r->host;
}
int guest_map_view(GuestMap *m,uint32_t base,uint32_t size,uint8_t *host,uint32_t share) {
    GuestRegion *r=host && share?place(m,base,size,host):NULL;
    if (r) r->share=share;
    return r!=NULL;
}
int guest_map_remove(GuestMap *m,uint32_t base) {
    for (GuestRegion **p=&m->regions;*p;p=&(*p)->next) {
        GuestRegion *r=*p;
        if (r->base!=base) continue;
        guest_map_touch(m,base,r->size);
        for (unsigned i=0;i<r->size>>16;i++) m->page[(base>>16)+i]=NULL;
        if (!r->share) m->committed-=r->size;
        *p=r->next;
        if (!r->share) free(r->host);
        free(r);
        return 1;
    }
    return 0;
}
const GuestRegion *guest_map_find(const GuestMap *m,uint32_t a) {
    for (const GuestRegion *r=m->regions;r;r=r->next)
        if (a>=r->base && a-r->base<r->size) return r;
    return NULL;
}
uint32_t guest_map_reserve(const GuestMap *m,uint32_t low,uint32_t high,uint32_t size,uint32_t align) {
    if (!size || align<65536 || (align&(align-1))) return 0;
    uint64_t a=((uint64_t)low+align-1)&~(uint64_t)(align-1);
    while (a+size<=high) {
        unsigned i=0,count=(size+65535)>>16;
        while (i<count && !m->page[(a>>16)+i]) i++;
        if (i==count) return (uint32_t)a;
        a=(a+((uint64_t)(i+1)<<16)+align-1)&~(uint64_t)(align-1);
    }
    return 0;
}
void guest_map_touch(GuestMap *m,uint32_t a,size_t n) {
    if (!n) return;
    __atomic_thread_fence(__ATOMIC_SEQ_CST); // the store before the look at the marks
    uint32_t last=(uint32_t)(((uint64_t)a+n-1)>>CODE_SHIFT);
    for (uint32_t i=a>>CODE_SHIFT;i<=last && i<CODE_PAGES;i++) if (m->code[i]) {
        __atomic_store_n(m->code+i,0,__ATOMIC_RELAXED);
        __atomic_add_fetch(m->version+i,1,__ATOMIC_RELEASE);
    }
}
