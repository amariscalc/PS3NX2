# PPU and the ARM64 backend

`source/ppu.c`, `ppu_fpu.inc` and `ppu_vmx.inc` hold one handler per instruction. `ppu_cache.c` decodes guest code into blocks of up to 64 operations and `ppu_jit.c` translates blocks that keep running into ARM64 code through `jit_memory.c` (libounce JIT on the console, `mmap` elsewhere).

## Translation

- Guest registers live in memory. Each block caches general, floating-point and vector registers in host registers and writes them back at exits.
- Integer, compare, rotate, multiply, carry and overflow forms, condition register logic, branches, load and store including update, reservation and byte-reversed forms, scalar floating point and a large part of AltiVec have direct translations.
- Remaining operations call the interpreter handler from native code. Reports call this *called*, never *translated*.
- Blocks chain through an in-code dispatcher indexed by program counter. Its entries carry the page version, so a store into guest code retires them.
- A memory fault or a store into a watched page leaves through a slow path with the exact guest state.

## Second tier: regions

A block that stays hot is compiled again together with its surroundings (`source/ppu_region.inc`). The unit is the loop around it: the strongly connected part of the control flow inside its 4 KiB page, up to several blocks.

- The registers used most keep one host register through the whole loop, not only through a block.
- Condition fields are computed when something reads them. A compare followed by its branch becomes one host compare and branch.
- A floating-point compare and its branch become one host compare and branch as well.
- Constants loaded by `li`, `lis`, `ori` and address arithmetic are folded.
- Repeated accesses check the page once and then use a host pointer. They are recognized through the same base register, through registers that an `addi` derived from it, and for `lvx` and `stvx` with a constant index.
- Direct branches inside the region cost no lookup. Calls through CTR and LR go through a table indexed by program counter.
- Page versions are checked at every loop head, so code that modifies itself falls back at once. Budget, faults and stores into code leave with the exact state.

## Counters in a run report

| Field | Meaning |
| --- | --- |
| `blocks` | decoded blocks |
| `regions` | loops compiled by the second tier |
| `native_blocks` | blocks with ARM64 code |
| `inlined`, `called` | operations translated, operations that call their handler |
| `translated` | share of executed instructions that ran as translated operations |

## Checks

- 23,232 cases over 484 encodings against QEMU's PowerPC CPU.
- RPCS3's decoder on every lookup key and 65,536 encoded words.
- 4,000 random programs per suite run (60,000 in a long run, 86 million instructions), with bursts of accesses around one address: translated code against single stepping, all registers and memory compared.

## Pending

FPSCR exception and class flags, regions across page borders, inlining of short guest functions.
