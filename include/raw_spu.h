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
    uint32_t limit; // zero keeps the one million step test limit
} SpuStats;
enum { SPU_OK, SPU_INVALID, SPU_UNKNOWN, SPU_LIMIT };
struct Ppu;
// A flat buffer for tests, or the address space of a mapped guest.
RawSpu *raw_create(uint8_t *ram, size_t size, SpuStats *stats);
RawSpu *raw_attach(struct Ppu *cpu, SpuStats *stats);
int raw_running(const RawSpu *s);
void raw_destroy(RawSpu *s);
int raw_word(RawSpu *s, uint32_t offset, int write, uint32_t *value);
int raw_tick(RawSpu *s);
#ifdef __cplusplus
}
#endif
