// SPDX-License-Identifier: MIT
// Native backend interface. A NULL result always means "use the interpreter".
#pragma once
#include "ppu.h"
typedef struct { PpuFn fn; uint32_t word; } PpuJitOp;
typedef struct PpuJit PpuJit;
typedef struct { uint32_t pc,version; void *native; } PpuEntryPoint;
typedef struct {
    const char *backend;   // arm64 or interpreter
    const char *failure;   // failed operation, NULL while healthy
    uint32_t result;       // platform result code of that operation
    unsigned blocks,resets;
    unsigned inlined;      // instructions translated to ARM64 code
    unsigned called;       // instructions that call their interpreter handler
    unsigned regions,region_blocks; // second tier
    size_t bytes;
} PpuJitInfo;
enum { PPU_SLOTS=1<<14, PPU_BLOCK=64, PPU_JIT_SERVICE=0x100 };
// left: budget, calls of interpreter handlers, step count at which the budget ends.
typedef struct { int64_t left; uint64_t translated,end; } PpuJitContext;
PpuJit *ppu_jit_create(void);
void ppu_jit_destroy(PpuJit *);
// NULL when the block cannot be compiled now.
void *ppu_jit_compile(PpuJit *,uint32_t pc,const PpuJitOp *,unsigned count,int control);
// Runs native blocks from entry. Returns a PpuStatus, plus PPU_JIT_SERVICE after a system call.
uint32_t ppu_jit_enter(PpuJit *,Ppu *,void *entry,const PpuEntryPoint *table,PpuJitContext *);
// Compiles a hot address with the code around it and installs an entry for every block. Returns their number.
unsigned ppu_jit_region(PpuJit *,const GuestMap *,uint32_t pc,uint32_t version,void (*install)(void *,PpuEntryPoint),void *user);
int ppu_jit_full(const PpuJit *);
void ppu_jit_reset(PpuJit *);
const PpuJitInfo *ppu_jit_info(const PpuJit *);
const PpuJitInfo *ppu_cache_jit(const PpuCache *);
