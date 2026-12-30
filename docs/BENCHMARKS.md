# Benchmarks

Measured on one virtual machine with two x86-64 cores, the same day, the same guest programs and the same compiler flags for both versions. ARM64 figures come from QEMU user emulation: only the ratio between versions means something, and floating point is dominated by QEMU's software arithmetic. **None of these numbers was taken on a console.**

## PPU recompiler, ARM64 under QEMU, MIPS, best of five

| Program | alpha.17 | alpha.18 | Ratio |
| --- | ---: | ---: | ---: |
| BENCH.ELF (59.1 M instructions, mixed) | 216.2 | 216.7 | 1.00 |
| Checksum loop | 747.3 | 783.7 | 1.05 |
| Sieve | 562.1 | 555.5 | 0.99 |
| Mandelbrot, double precision | 184.4 | 188.8 | 1.02 |
| AltiVec | 130.2 | 129.7 | 1.00 |
| Recursive calls | 467.4 | 504.6 | 1.08 |

**The target of a clearly faster PPU recompiler was not reached.** The mixed program is dominated by the software floating point of QEMU, which the shorter code for checks, copies and vector addresses does not touch. Whether that code helps on a processor with real floating point has to be measured on the console.

## SPU, ARM64 under QEMU

Blocks of code are found again when a task system reloads them. Time for the same program before and after that change, one PPU lane off:

| Program | Before | After |
| --- | ---: | ---: |
| mars_schedule (PSL1GHT) | 19.9 s | 6.5 s |
| marsjq (PSL1GHT) | not finished in 25 s | 11.4 s |

The share of translated instructions is in [SPU](SPU.md).

## Software RSX, x86-64, serial emulation, frames per second, best of three

| Program | alpha.17 | alpha.18 |
| --- | ---: | ---: |
| ARENA.ELF (1280 x 720) | 23.5 | 23.6 |
| SHADER.ELF (1280 x 720) | 26.5 | 27.5 |

No change beyond the noise of the measurement.

## Guest PPU threads, x86-64, two cores

PPULANES splits the same amount of work per thread:

| Guest threads | No lane | One lane |
| --- | ---: | ---: |
| 1 | 11.3 ms | 11.0 ms |
| 2 | 22.2 ms | 11.6 ms |
| 4 | 44.3 ms | 22.6 ms |

## Shaders and scaling

- Compiling a shader module with the pinned UAM2: about 13 ms each on the PC. Not measured on the console.
- FSR 1 on the CPU: 30 to 48 ms per frame on the PC. The GPU version has only run on a software Vulkan driver, whose speed says nothing about a GPU, so no time is given.

## How to repeat

```bash
bash tools/build_labs.sh /tmp/labs
core=$(sed "s,[^ ]*,source/&.c,g" source/core.list)
gcc -std=c11 -D_DEFAULT_SOURCE -ffp-contract=off -O2 -Iinclude tests/test_labs.c source/report.c $core -lm -pthread -o /tmp/labs-test
/tmp/labs-test /tmp/labs/BENCH.elf
SPU_WORKERS=2 THREADS=1 /tmp/labs-test /tmp/labs/SPUPARALLEL.elf
```

On the console, run BENCH.ELF, SPUPARALLEL.ELF, GPUSTRESS.ELF and GAMEENGINE.ELF once with each value of *Núcleos* and compare `ppu_mips`, `spu_mips`, `fps` and the counts of direct and copied frames in the exported reports.
