// SPDX-License-Identifier: MIT
// Native backend interface. A NULL result always means "use the interpreter".
#pragma once
#include "ppu.h"
typedef struct { PpuFn fn; uint32_t word; } PpuJitOp;
// Returns PPU_OK, or status | instruction index << 8 when an instruction stopped the block.
typedef uint32_t (*PpuNative)(Ppu *);
typedef struct PpuJit PpuJit;
typedef struct {
    const char *backend;   // arm64 or interpreter
    const char *failure;   // failed operation, NULL while healthy
    uint32_t result;       // platform result code of that operation
    unsigned blocks,inlined,called,resets;
    size_t bytes;
} PpuJitInfo;
PpuJit *ppu_jit_create(void);
void ppu_jit_destroy(PpuJit *);
PpuNative ppu_jit_compile(PpuJit *,uint32_t pc,const PpuJitOp *,unsigned count,int control);
int ppu_jit_full(const PpuJit *);
void ppu_jit_reset(PpuJit *);
const PpuJitInfo *ppu_jit_info(const PpuJit *);
const PpuJitInfo *ppu_cache_jit(const PpuCache *);
