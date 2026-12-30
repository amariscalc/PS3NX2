// SPDX-License-Identifier: MIT
#ifndef PS3NX2_PPU_H
#define PS3NX2_PPU_H
#include <stddef.h>
#include <stdint.h>
#include "guest_map.h"

typedef enum {
    PPU_OK, PPU_STOP, PPU_BAD_ADDRESS, PPU_UNSUPPORTED, PPU_BUDGET, PPU_DEADLOCK, PPU_TRAP,
    PPU_REDECODE // internal: the store succeeded and retired predecoded code
} PpuStatus;

typedef struct PpuCache PpuCache;
typedef struct Ppu {
    uint8_t vr[32][16]; // big-endian byte order
    double fpr[32];
    uint64_t ctr;
    uint32_t cr;
    uint32_t fpscr,vrsave;
    uint8_t so,ov,ca,xer_count;
    uint8_t vsat,vnj; // VSCR
    uint64_t reservation;
    unsigned reserved_bytes;
    uint64_t reserved_value;
    PpuStatus (*syscall_fn)(struct Ppu *);
    PpuStatus (*io)(struct Ppu *, uint32_t, int, uint32_t *);
    PpuStatus (*tick)(struct Ppu *);
    uint64_t (*timebase)(struct Ppu *);
    void *user;
    uint64_t gpr[32], lr;
    uint32_t pc;
    // Either a flat test buffer (map==NULL) or the sparse guest address space.
    uint8_t *memory;
    size_t size;
    GuestMap *map;
    uint64_t steps;
    uint64_t host_scalar_mode,host_vector_mode; // floating point control values for native code
} Ppu;

// Executes one decoded instruction. Control flow handlers write pc, others leave it alone.
typedef PpuStatus (*PpuFn)(Ppu *,uint32_t);
// Returns NULL for words that are not Cell PPU instructions.
PpuFn ppu_decode(uint32_t word,int *control);

// Block cache for mapped guests. Blocks end at control flow and 4 KiB boundaries.
typedef struct { uint64_t decoded,hits,retired,fallback,native; } PpuCacheStats; // native: instructions executed as translated code
PpuCache *ppu_cache_create(void);
void ppu_cache_heat(PpuCache *,unsigned slices); // samples that make an address hot, 0 keeps the first tier
void ppu_cache_interpret(PpuCache *); // never translate, before the first run
void ppu_cache_destroy(PpuCache *);
const PpuCacheStats *ppu_cache_stats(const PpuCache *);
// Runs whole blocks while they fit in budget. Falls back to single steps.
PpuStatus ppu_cache_run(PpuCache *,Ppu *,uint64_t budget);

void ppu_init(Ppu *cpu, uint8_t *memory, size_t size, uint32_t entry);
PpuStatus ppu_read32(const Ppu *cpu, uint64_t address, uint32_t *value);
PpuStatus ppu_write32(Ppu *cpu, uint64_t address, uint32_t value);
PpuStatus ppu_d_transfer(Ppu *,unsigned op,unsigned rt,unsigned ra,uint64_t addr);
PpuStatus ppu_step(Ppu *cpu);
PpuStatus ppu_run(Ppu *cpu, uint64_t budget);
const char *ppu_status(PpuStatus status);
// Drop reservations and predecoded code covered by a host-side write.
void ppu_dirty(Ppu *cpu,uint64_t address,size_t size);
static inline uint8_t *ppu_at(const Ppu *c,uint64_t a,size_t n) {
    if (c->map) return guest_map_at(c->map,(uint32_t)a,n);
    return c->memory && a<=c->size && n<=c->size-a ? c->memory+a : NULL;
}
// Run a fixed synthetic test; no user code or PS3 firmware required.
int ppu_selftest(void);
#endif
