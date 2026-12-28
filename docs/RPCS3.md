# RPCS3 upstream integration

Upstream is pinned at 127867be7ace3eb40b2bdc0ac0b2e75bfedce18b. Initialize sources with `git submodule update --init --recursive`.

## Current linked subset

The C++23 adapter includes RPCS3's original `Emu/Cell/PPUOpcodes.h` and uses its `ppu_opcode_t` field accessors for the existing C interpreter. It also checks fixed instruction encodings against RPCS3's `ppu_instructions` helpers. Existing guest memory, instruction execution and stop/budget behavior remain local. RPCS3's complete interpreter, dispatch table, JIT, LV2, SPU and RSX are **not linked**. Host tests compare 65,536 deterministic instruction words and rerun the previous PPU/ELF regression suite in both modes.

The native build defaults to `WITH_RPCS3=1`; `WITH_RPCS3=0` brings back the original standalone build. The optional Drako3D adapter builds against its pinned public API and statically links the debug library when `WITH_DRAKO3D=1`. Its bounded buffer transfer is not an RSX renderer. It must still be validated on the real device.

## Next integration boundary

The upstream CMake configuration is C++23 and exposes `rpcs3_emu` as a static library, but desktop targets and dependencies are not appropriate for Switch 2. A separate native core target must resolve platform dependencies before it can link that library. Keep upstream license notices intact. Do not equate host compilation with native execution. Use synthetic programs and freely distributable homebrew for integration tests.
