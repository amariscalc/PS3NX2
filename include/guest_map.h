// SPDX-License-Identifier: MIT
// Sparse 32-bit guest address space. Host memory is committed per region, so a
// PS3 executable with a segment at 0x10000000 costs its own size, not 256 MiB.
#ifndef PS3NX2_GUEST_MAP_H
#define PS3NX2_GUEST_MAP_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { MAP_PAGE=65536, MAP_PAGES=65536, CODE_SHIFT=12, CODE_PAGES=1<<20 };
typedef struct GuestRegion {
    struct GuestRegion *next;
    uint32_t base,size;
    uint8_t *host;
    uint32_t share;          // identifier of the shared block it shows, whose owner keeps the memory
} GuestRegion;
typedef struct {
    uint8_t *page[MAP_PAGES];
    // Predecoded code tracking at 4 KiB. A store into a marked page bumps its
    // version, which retires every block decoded from it.
    uint8_t *code;
    uint32_t *version;
    GuestRegion *regions;
    uint64_t committed,peak;
} GuestMap;

GuestMap *guest_map_create(void);
void guest_map_destroy(GuestMap *map);
// base and size are 64 KiB aligned. Returns NULL when they overlap or host memory is short.
uint8_t *guest_map_add(GuestMap *map,uint32_t base,uint32_t size);
// Shows memory of the caller at a guest address. Several addresses may show the same block.
int guest_map_view(GuestMap *map,uint32_t base,uint32_t size,uint8_t *host,uint32_t share);
int guest_map_remove(GuestMap *map,uint32_t base);
const GuestRegion *guest_map_find(const GuestMap *map,uint32_t address);
// First free range inside [low,high), or 0.
uint32_t guest_map_reserve(const GuestMap *map,uint32_t low,uint32_t high,uint32_t size,uint32_t align);
void guest_map_touch(GuestMap *map,uint32_t address,size_t size);

// Host pointer for a span that lies inside contiguous host memory, else NULL.
static inline uint8_t *guest_map_at(const GuestMap *m,uint32_t a,size_t n) {
    uint8_t *p=m->page[a>>16];
    size_t off=a&65535;
    if (!p) return NULL;
    if (n>65536-off) {
        if (n>UINT32_MAX-a) return NULL;
        for (size_t i=65536-off,k=1;i<n;i+=65536,k++)
            if (m->page[(a>>16)+k]!=p+k*65536) return NULL;
    }
    return p+off;
}
#endif
