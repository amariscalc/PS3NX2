// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct RawSpu RawSpu;
typedef struct {
    uint32_t steps, get_bytes, put_bytes, received, sent, pc, opcode;
} SpuStats;
enum { SPU_OK, SPU_INVALID, SPU_UNKNOWN, SPU_LIMIT };
RawSpu *raw_create(uint8_t *ram, size_t size, SpuStats *stats);
void raw_destroy(RawSpu *s);
int raw_word(RawSpu *s, uint32_t offset, int write, uint32_t *value);
int raw_tick(RawSpu *s);
#ifdef __cplusplus
}
#endif
