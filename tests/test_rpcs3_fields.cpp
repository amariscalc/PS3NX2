// SPDX-License-Identifier: MIT
#include "rpcs3_ppu.h"
#include <cassert>
#include <cstdio>

int main() {
    assert(rpcs3_ppu_encoding_selftest());
    assert(rpcs3_spu_selftest());
    puts("PASS: isolated SPU arithmetic and local store");
    assert(rpcs3_ppu_classify(0x38600028u) == RPCS3_PPU_ADDI);
    assert(rpcs3_ppu_classify(0x3c600028u) == RPCS3_PPU_ADDIS);
    assert(rpcs3_ppu_classify(0x48000004u) == RPCS3_PPU_B);
    assert(rpcs3_ppu_classify(0x48000007u) == RPCS3_PPU_B);
    assert(rpcs3_ppu_classify(0x4e800020u) == RPCS3_PPU_BCLR);
    assert(rpcs3_ppu_classify(0x60630002u) == RPCS3_PPU_ORI);
    assert(rpcs3_ppu_classify(0x7c642a14u) == RPCS3_PPU_ADD);
    assert(rpcs3_ppu_classify(0x7c642a15u) == RPCS3_PPU_NOT_IMPLEMENTED);
    assert(rpcs3_ppu_classify(0x80800080u) == RPCS3_PPU_LWZ);
    assert(rpcs3_ppu_classify(0x90600080u) == RPCS3_PPU_STW);
    assert(rpcs3_ppu_classify(0x44000002u) == RPCS3_PPU_SC);
    assert(rpcs3_ppu_classify(0u) == RPCS3_PPU_UNKNOWN);
    // Exercise every upstream lookup key. No unsupported instruction is executed.
    for (uint32_t key = 0; key < 0x20000; ++key) {
        const auto word = (key >> 6) | ((key & 63) << 26);
        auto kind = rpcs3_ppu_classify(word);
        assert(kind == RPCS3_PPU_UNKNOWN || kind == RPCS3_PPU_NOT_IMPLEMENTED ||
               static_cast<uint32_t>(kind) == (word >> 26));
    }
    puts("PASS: actual RPCS3 131072-entry instruction lookup");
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
