// SPDX-License-Identifier: MIT
#include "rpcs3_ppu.h"
extern "C" {
#include "ppu.h"
}
#include <cassert>
#include <cstdio>

int main() {
    assert(rpcs3_ppu_encoding_selftest());
    assert(rpcs3_spu_selftest());
    puts("PASS: isolated SPU arithmetic and local store");
    // Both decoders must agree on every one of RPCS3's 131072 lookup keys.
    // eciwx, ecowx and dcbi are listed upstream but trap in user mode.
    unsigned known=0;
    for (uint32_t key=0;key<0x20000;++key) {
        const uint32_t word=(key>>6)|((key&63)<<26);
        const uint32_t xo=(word>>1)&1023;
        const bool excluded=(word>>26)==31 && (xo==310 || xo==438 || xo==470);
        const bool ours=ppu_decode(word,nullptr)!=nullptr;
        assert(ours==(rpcs3_ppu_known(word) && !excluded));
        known+=ours;
    }
    printf("PASS: decoder agrees with RPCS3 on 131072 keys (%u executable)\n",known);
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
