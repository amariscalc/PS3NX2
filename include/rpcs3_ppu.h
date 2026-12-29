// SPDX-License-Identifier: MIT
#ifndef PS3NX2_RPCS3_PPU_H
#define PS3NX2_RPCS3_PPU_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t main_op, rt, ra, rb, unsigned_imm, branch_absolute, branch_link;
    int32_t signed_imm, branch_disp;
} Rpcs3PpuFields;

// Nonzero when RPCS3's instruction table names this encoding.
int rpcs3_ppu_known(uint32_t instruction);

// The input is a host-order 32-bit instruction, not a byte pointer.
Rpcs3PpuFields rpcs3_ppu_decode_fields(uint32_t instruction);
int rpcs3_spu_selftest(void);
int rpcs3_ppu_encoding_selftest(void);
#ifdef __cplusplus
}
#endif
#endif
