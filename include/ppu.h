// SPDX-License-Identifier: MIT
#ifndef PS3NX2_PPU_H
#define PS3NX2_PPU_H
#include <stddef.h>
#include <stdint.h>

typedef enum {
    PPU_OK, PPU_STOP, PPU_BAD_ADDRESS, PPU_UNSUPPORTED, PPU_BUDGET, PPU_DEADLOCK
} PpuStatus;

typedef struct Ppu {
    uint8_t vr[32][16];
    double fpr[32];
    uint64_t ctr;
    uint32_t cr;
    uint64_t reservation;
    unsigned reserved_bytes;
    PpuStatus (*syscall_fn)(struct Ppu *);
    PpuStatus (*io)(struct Ppu *, uint32_t, int, uint32_t *);
    PpuStatus (*tick)(struct Ppu *);
    void *user;
    uint64_t gpr[32], lr;
    uint32_t pc;
    uint8_t *memory;
    size_t size;
    uint64_t steps;
} Ppu;

void ppu_init(Ppu *cpu, uint8_t *memory, size_t size, uint32_t entry);
PpuStatus ppu_read32(const Ppu *cpu, uint64_t address, uint32_t *value);
PpuStatus ppu_write32(Ppu *cpu, uint64_t address, uint32_t value);
PpuStatus ppu_d_transfer(Ppu *,unsigned op,unsigned rt,unsigned ra,uint64_t addr);
PpuStatus ppu_step(Ppu *cpu);
PpuStatus ppu_run(Ppu *cpu, uint64_t budget);
const char *ppu_status(PpuStatus status);
// Run a fixed synthetic test; no user code or PS3 firmware required.
int ppu_selftest(void);
#endif
