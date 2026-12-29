// SPDX-License-Identifier: MIT
// Big-endian on disk. Offsets are repeated as strings for the assembly stub.
#pragma once
#include <stdint.h>
typedef struct {
    uint64_t gpr[32];   // 0
    uint64_t fpr[32];   // 256
    uint8_t vr[32][16]; // 512
    uint8_t vscr[16];   // 1024
    uint64_t cr,xer,ctr,fpscr; // 1040
    uint64_t word,fault;       // 1072
    uint8_t mem[256];   // 1088
} Record;
_Static_assert(sizeof(Record)==1344,"record layout");
#define OFF_FPR "256"
#define OFF_VR "512"
#define OFF_VSCR "1024"
#define OFF_CR "1040"
#define OFF_XER "1048"
#define OFF_CTR "1056"
#define OFF_FPSCR "1064"
#define TEST_MEMORY 0x30000000
