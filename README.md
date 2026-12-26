# PS3NX2

Experimental native PlayStation 3 emulation research for Nintendo Switch 2, by **@amariscalc**.

## Current status

A small native homebrew frontend and a portable, experimental PowerPC PPU instruction interpreter. The interpreter runs a fixed synthetic program and a tiny synthetic static ELF64, uses big-endian bounded guest memory, and stops on unsupported instructions or an instruction budget. A runtime diagnostic checks the host ABI, bounded heap allocation, 64-bit C atomics, monotonic clock and POSIX thread creation/join. It is not RPCS3 yet and cannot run PS3 games or firmware.

## Building

Use devkitPro with [ounce-devkit](https://github.com/ouncebrew/ounce-devkit) and libounce installed, or the local Docker image named `ounce-devkit`.

```bash
bash switch2.sh 2>&1 | tee build-ps3nx2.log
```

Expected output: `PS3NX2.nro`. Run through your existing homebrew environment. Press **A** to run the synthetic PPU test; **X** tests the ELF loader followed by interpretation; **B** runs the runtime diagnostic; **+** exits. The diagnostic only uses ordinary application memory and reports lock-free atomics separately from functional success.

The portable components can be tested independently on a 64-bit little-endian POSIX host with a C11 compiler:

```bash
bash test-host.sh
```

## Architecture

- `source/main.c` — Switch 2 presentation and input
- `source/ppu.c`, `include/ppu.h` — tiny portable interpreter and guest-memory access
- `source/elf64.c`, `include/elf64.h` — bounded static PPC64 ELF importer for synthetic direct-entry programs
- `source/platform_probe.c`, `include/platform_probe.h` — portable runtime capability checks
- `tests/test_ppu.c`, `tests/test_platform.c` — host regression tests
- `docs/PORTING.md` — engineering checkpoints for upstream integration

The first target is correctness of deterministic CPU tests; performance, SPUs, PS3 system calls and GPU emulation are not implemented. No firmware, game data, keys, or telemetry are included.

References: [RPCS3](https://github.com/RPCS3/rpcs3), [PS5SX3](https://github.com/Swordpdf/PS5SX3), [libounce](https://github.com/ouncebrew/libounce). Credits to their contributors. The current bootstrap is original MIT-licensed code; upstream GPL-2.0-only code has not been incorporated.
