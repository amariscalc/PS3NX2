// SPDX-License-Identifier: MIT
#include "rpcs3_ppu.h"
#include <cassert>
#include <cstdio>

int main() {
    assert(rpcs3_ppu_encoding_selftest());
    uint32_t word = 0x12345678;
    // Deterministic field parity, including signed immediates and branches.
    for (unsigned i = 0; i < 65536; ++i) {
        word = word * 1664525u + 1013904223u;
        auto f = rpcs3_ppu_decode_fields(word);
        assert(f.main_op == word >> 26);
        assert(f.rt == ((word >> 21) & 31));
        assert(f.ra == ((word >> 16) & 31));
        assert(f.rb == ((word >> 11) & 31));
        assert(f.unsigned_imm == (word & 65535));
        assert(f.signed_imm == int32_t(word & 0x7fff) - int32_t(word & 0x8000));
        assert(f.branch_disp == int32_t(word & 0x01fffffc) - int32_t(word & 0x02000000));
        assert(f.branch_absolute == ((word >> 1) & 1));
        assert(f.branch_link == (word & 1));
    }
    puts("PASS: real RPCS3 PPU field decoder and encoder (65536 words)");
}
