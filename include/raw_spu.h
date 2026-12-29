// SPDX-License-Identifier: MIT
// RawSPU problem state: the memory mapped window the PPU uses to drive an SPU.
#pragma once
#include "spu.h"
Spu *raw_create(uint8_t *ram,size_t size,SpuStats *stats); // flat test memory
SpuStatus raw_word(Spu *,uint32_t offset,int write,uint32_t *value);
SpuStatus raw_tick(Spu *,unsigned budget);
static inline int raw_running(const Spu *s) { return s && s->state==SPU_RUNNING; }
