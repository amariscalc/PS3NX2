# RPCS3 upstream integration

Upstream is pinned at 127867be7ace3eb40b2bdc0ac0b2e75bfedce18b. Initialize sources with `git submodule update --init --recursive`.

## Current use

PPU execution, loading and the runtime library are local C code. RPCS3 is used in three ways:

- `source/rpcs3_spu.cpp` includes `SPUOpcodes.h` for RawSPU decoding, and is linked into the NRO.
- `source/rpcs3_ppu.cpp` includes `PPUOpcodes.h` and `PPUAnalyser.h`. The host tests require the local decoder to agree with `ppu_decoder<ppu_itype>` on all 131,072 keys, apart from eciwx, ecowx and the privileged dcbi.
- `PPUModule.cpp`, `Modules/sys*.cpp` and `lv2/*` at the pinned revision are the behavioral reference for NIDs, PRX linking, process startup and error codes. No code from those files is copied.

Instruction semantics are compared with QEMU's PowerPC emulation instead of RPCS3's interpreter, which cannot be linked without its memory manager, configuration and LLVM layers. `tests/oracle_ppu.c` runs one instruction with a complete register image, `tests/test_ppu_diff.c` generates and checks the cases. Excluded from the comparison: Cell-only vector transfers, estimates, reservations, dcbz, SPR moves and lmw/stmw, which have unit tests or no exact reference.

## Next integration boundary

The upstream CMake configuration is C++23 and exposes `rpcs3_emu` as a static library, but desktop targets and dependencies are not appropriate for Switch 2. A separate native core target must resolve platform dependencies before it can link that library. Keep upstream license notices intact. Do not equate host compilation with native execution. Use synthetic programs and freely distributable homebrew for integration tests.
