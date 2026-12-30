# Benchmarks

Measured on one virtual machine with two x86-64 cores, the same day, the same guest programs and the same compiler flags for both versions. ARM64 figures come from QEMU user emulation: only the ratio between versions means something, and floating point is dominated by QEMU's software arithmetic. **None of these numbers was taken on a console.**

## PPU recompiler, ARM64 under QEMU, MIPS, best of three

| Program | alpha.16 | alpha.17 | Ratio |
| --- | ---: | ---: | ---: |
| BENCH.ELF (59.1 M instructions, mixed) | 171.7 | 218.4 | 1.27 |
| Checksum loop | 341.2 | 760.5 | 2.23 |
| Sieve | 237.7 | 562.3 | 2.37 |
| Mandelbrot, double precision | 143.3 | 185.0 | 1.29 |
| AltiVec | 81.6 | 130.4 | 1.60 |
| Recursive calls | 244.8 | 474.5 | 1.94 |

## Software RSX, x86-64, serial emulation, frames per second

| Program | alpha.16 | alpha.17 | Ratio |
| --- | ---: | ---: | ---: |
| MESH.ELF (256 x 144) | 795 | 1,421 | 1.79 |
| SHADER.ELF (1280 x 720) | 17.2 | 27.7 | 1.61 |
| ARENA.ELF (1280 x 720) | 13.0 | 23.7 | 1.82 |

MESH.ELF ran at 1,902 frames per second in alpha.15. That renderer recognized a few fixed programs and never executed the fragment microcode, so its speed is not recovered in full.

## Threads, x86-64, two cores

| Measurement | One thread | With threads |
| --- | ---: | ---: |
| SPUPARALLEL, four SPUs, two workers | about 40 ms | about 24 ms |
| SHADER.ELF, RSX on its own thread, real clock | 26.6 fps | 21.7 fps |
| ARENA.ELF, RSX on its own thread, real clock | 23.8 fps | 20.4 fps |
| GAMEENGINE.ELF, RSX thread and two SPU workers, real clock | 17.7 fps | 15.7 fps |

SPU workers scale. The RSX thread **loses 11 to 18 % on this machine with the software renderer**: the renderer already occupies both cores, and the emulation thread now competes with it. The separation is meant for the GPU backend, where the RSX thread mostly waits, and for a processor with more cores. Whether it wins on the console has to be measured there; *Núcleos: Un hilo* is the comparison.

## How to repeat

```bash
bash tools/build_labs.sh /tmp/labs
core=$(sed "s,[^ ]*,source/&.c,g" source/core.list)
gcc -std=c11 -D_DEFAULT_SOURCE -ffp-contract=off -O2 -Iinclude tests/test_labs.c source/report.c $core -lm -pthread -o /tmp/labs-test
/tmp/labs-test /tmp/labs/BENCH.elf
SPU_WORKERS=2 THREADS=1 /tmp/labs-test /tmp/labs/SPUPARALLEL.elf
```

On the console, run BENCH.ELF, SPUPARALLEL.ELF, GPUSTRESS.ELF and GAMEENGINE.ELF once with each value of *Núcleos* and compare `ppu_mips`, `spu_mips`, `fps` and the counts of direct and copied frames in the exported reports.
