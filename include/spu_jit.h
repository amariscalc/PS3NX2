// SPDX-License-Identifier: MIT
#pragma once
#include "spu.h"
typedef struct SpuJit SpuJit;
typedef struct { uint32_t pc,version; void *native; } SpuEntryPoint;
typedef struct {
    const char *backend,*failure;
    uint32_t result;
    unsigned loops;        // blocks that keep their registers while they repeat
    unsigned blocks,shared,resets;
    unsigned inlined,called;      // instructions translated to ARM64, and left to interpreter calls
    size_t bytes;
} SpuJitInfo;
enum { SPU_SLOTS=2048, SPU_BLOCK=96 };
SpuJit *spu_jit_create(void);
void spu_jit_destroy(SpuJit *);
const SpuJitInfo *spu_jit_info(const SpuJit *);
void *spu_jit_compile(SpuJit *,uint32_t pc,const uint32_t *words,const SpuFn *fn,unsigned count,int control,uint32_t tag); // tag of the calling thread, see host_lock.h
int spu_jit_full(const SpuJit *);
int spu_jit_shareable(const SpuJit *);   // code stays executable while more is added
void spu_jit_reset(SpuJit *);
unsigned spu_jit_generation(const SpuJit *);
// Enters native code at entry. Returns status | instruction index << 8. *left is the remaining budget.
uint32_t spu_jit_enter(SpuJit *,Spu *,void *entry,SpuEntryPoint *table,int64_t *left);
