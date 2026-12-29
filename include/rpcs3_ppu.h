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

// Supported values share major opcodes with the local execution switch.
// Unknown/recognized but unsupported instructions never get executed.
typedef enum {
    RPCS3_PPU_UNKNOWN = 0,
    RPCS3_PPU_NOT_IMPLEMENTED = 1,
    RPCS3_PPU_MULLI = 7,
    RPCS3_PPU_CMPI = 11,
    RPCS3_PPU_BC = 16,
    RPCS3_PPU_SC = 17,
    RPCS3_PPU_LD = 58,
    RPCS3_PPU_STD = 62,
    RPCS3_PPU_X = 31,
    RPCS3_PPU_ADDI = 14,
    RPCS3_PPU_ADDIS = 15,
    RPCS3_PPU_B = 18,
    RPCS3_PPU_BCLR = 19,
    RPCS3_PPU_ORI = 24,
    RPCS3_PPU_ADD = 31,
    RPCS3_PPU_LWZ = 32,
    RPCS3_PPU_STW = 36
} Rpcs3PpuKind;
Rpcs3PpuKind rpcs3_ppu_classify(uint32_t instruction);

// The input is a host-order 32-bit instruction, not a byte pointer.
Rpcs3PpuFields rpcs3_ppu_decode_fields(uint32_t instruction);
int rpcs3_spu_selftest(void);
int rpcs3_ppu_encoding_selftest(void);
#ifdef __cplusplus
}
#endif
#endif
