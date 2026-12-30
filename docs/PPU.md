# PPU and the ARM64 backend

`source/ppu.c`, `ppu_fpu.inc` and `ppu_vmx.inc` hold one handler per instruction. `ppu_cache.c` decodes guest code into blocks of up to 64 operations and `ppu_jit.c` translates blocks that keep running into ARM64 code through `jit_memory.c` (libounce JIT on the console, `mmap` elsewhere).

## Translation

- Guest registers live in memory. Each block caches general, floating-point and vector registers in host registers and writes them back at exits.
- Integer, compare, rotate, multiply, carry and overflow forms, condition register logic, branches, load and store including update, reservation and byte-reversed forms, scalar floating point and a large part of AltiVec have direct translations.
- Remaining operations call the interpreter handler from native code. Reports call this *called*, never *translated*.
- Blocks chain through an in-code dispatcher indexed by program counter. Its entries carry the page version, so a store into guest code retires them.
- A memory fault or a store into a watched page leaves through a slow path with the exact guest state.

## Counters in a run report

| Field | Meaning |
| --- | --- |
| `blocks` | decoded blocks |
| `native_blocks` | blocks with ARM64 code |
| `inlined`, `called` | operations translated, operations that call their handler |
| `translated` | share of executed instructions that ran as translated operations |

## Checks

- 23,232 cases over 484 encodings against QEMU's PowerPC CPU.
- RPCS3's decoder on every lookup key and 65,536 encoded words.
- 4,000 random programs per suite run (40,000 in a long run): translated code against single stepping, all registers and memory compared.

## Pending

FPSCR exception and class flags, constant propagation across blocks, dead flag elimination across blocks, one host thread per guest thread.
