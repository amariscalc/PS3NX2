# SPU

`source/spu.c` and `spu_ops.inc` implement the SPU instruction set, `spu_tables.inc` holds the estimate tables from RPCS3 (GPL-2.0). `spu_cache.c` decodes blocks and `spu_jit.c` recompiles them to ARM64 with NEON registers. Translated blocks are shared by every SPU that runs the same bytes.

- 256 KiB local store, channels, both mailbox directions, signal registers in OR and overwrite mode, decrementer and events.
- MFC queue of 16 commands: GET, PUT, fences, barriers, list commands with stall-and-notify, GETLLAR, PUTLLC, PUTLLUC and PUTQLLUC. A store by anyone else to a reserved line clears the reservation.
- RawSPU (`raw_spu.c`) and LV2 thread groups (`spu_threads.inc`): images, arguments, event queues and ports, group exit, join, suspension, priorities.
- SPUs run on up to four host threads, or in turns on the emulation thread for repeatable runs. See [threads](MULTICORE.md).

## Checks

RPCS3's own interpreter is compiled as the reference: 148 opcodes, 37,888 cases, no mismatch. 2,208 results of the reciprocal estimate interpolation are accepted with a difference of one unit in the last place. 3,000 random programs give the same state in the interpreter, the block cache and the ARM64 code.

## Recompiler

Every arithmetic, logical, shift, shuffle, compare, estimate, conversion and double precision instruction has a NEON form. Loops that branch to their own start stay in host registers between passes. What still calls a handler: channel instructions that may stall, `stop`, interrupts and moves to special registers.

| Program | Translated share of executed instructions, alpha.16 | alpha.17 |
| --- | ---: | ---: |
| CELL | about 45 % | 45 % (short programs, mostly channels) |
| SPURS | about 70 % | 70 % (short programs, mostly channels) |
| SPURSJOBS | not available | 91 % |

## Pending

Isolated mode, SPU profiling channels, regions over several blocks.
