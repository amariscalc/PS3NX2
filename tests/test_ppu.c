// SPDX-License-Identifier: MIT
#include "ppu.h"
#include "elf64.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    assert(ppu_selftest());
    assert(elf64_selftest());
    uint8_t mem[128] = {0};
    Ppu c;
    uint32_t value;
    ppu_init(&c, mem, sizeof(mem), 0);
    assert(ppu_read32(&c, 1, &value) == PPU_BAD_ADDRESS);
    assert(ppu_write32(&c, 128, 1) == PPU_BAD_ADDRESS);
    assert(ppu_read32(&c, UINT64_MAX, &value) == PPU_BAD_ADDRESS);
    assert(ppu_write32(&c, 124, 0x12345678) == PPU_OK);
    assert(mem[124] == 0x12 && mem[127] == 0x78);
    assert(ppu_read32(&c, 124, &value) == PPU_OK && value == 0x12345678);
    const uint32_t code[] = {
        0x3c60ffff, // lis r3,-1
        0x6063ffff, // ori r3,r3,65535
        0x38800003, // li r4,3
        0x7ca32214, // add r5,r3,r4
        0x48000008, // b +8 skips unsupported instruction
        0,
        0x4e800020  // blr
    };
    for (size_t i=0;i<sizeof(code)/sizeof(code[0]);++i)
        assert(ppu_write32(&c, 4*i, code[i]) == PPU_OK);
    assert(ppu_run(&c, 20) == PPU_STOP);
    assert(c.gpr[3] == UINT64_MAX && c.gpr[5] == 2 && c.steps == 6);
    ppu_init(&c, mem, sizeof(mem), 0);
    assert(ppu_write32(&c, 0, 0x48000000) == PPU_OK); // branch to self
    assert(ppu_run(&c, 10) == PPU_BUDGET && c.steps == 10 && c.pc == 0);
    assert(ppu_write32(&c, 0, 0) == PPU_OK);
    assert(ppu_step(&c) == PPU_UNSUPPORTED && c.pc == 0 && c.steps == 10);
    assert(ppu_write32(&c, 0, 0x8060007f) == PPU_OK); // misaligned lwz
    assert(ppu_step(&c) == PPU_BAD_ADDRESS && c.pc == 0);
    ppu_init(&c, mem, sizeof(mem), 0);
    assert(ppu_write32(&c, 0, 0x48000009) == PPU_OK); // bl +8
    assert(ppu_write32(&c, 8, 0x4e800020) == PPU_OK);
    assert(ppu_step(&c) == PPU_OK && c.lr == 4 && c.pc == 8);
    assert(ppu_step(&c) == PPU_OK && c.pc == 4);
    // A recognized but unsupported instruction must not change architectural state.
    ppu_init(&c, mem, sizeof(mem), 0);
    c.gpr[3] = 123;
    assert(ppu_write32(&c, 0, 0x7c642a15u) == PPU_OK); // add. r3,r4,r5
    assert(ppu_step(&c) == PPU_UNSUPPORTED);
    assert(c.pc == 0 && c.steps == 0 && c.gpr[3] == 123);
    assert(ppu_write32(&c, 0, 0x44000002u) == PPU_OK); // sc
    assert(ppu_step(&c) == PPU_UNSUPPORTED);
    assert(c.pc == 0 && c.steps == 0);
    puts("PASS: ELF loader, PPU synthetic program, endian, arithmetic, branch, bounds, and budget");
    return 0;
}
