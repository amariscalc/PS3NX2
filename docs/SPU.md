# SPU

`source/spu.c` and `spu_ops.inc` implement the SPU instruction set, `spu_tables.inc` holds the estimate tables from RPCS3 (GPL-2.0). `spu_cache.c` decodes blocks and `spu_jit.c` recompiles them to ARM64 with NEON registers. Translated blocks are shared by every SPU that runs the same bytes.

- 256 KiB local store, channels, both mailbox directions, signal registers in OR and overwrite mode, decrementer and events.
- MFC queue of 16 commands: GET, PUT, fences, barriers, list commands with stall-and-notify, GETLLAR, PUTLLC, PUTLLUC and PUTQLLUC. A store by anyone else to a reserved line clears the reservation.
- RawSPU (`raw_spu.c`) and LV2 thread groups (`spu_threads.inc`): images, arguments, event queues and ports, group exit, join, suspension, priorities.
- SPUs run on up to four host threads, or in turns on the emulation thread for repeatable runs. See [threads](MULTICORE.md).

## Checks

RPCS3's own interpreter is compiled as the reference: 148 opcodes, 37,888 cases, no mismatch. 2,151 results differ, and the test computes each of them again with the documented simplification of that interpreter: all of them match exactly, see [accepted differences](TOLERANCES.md). 700 random programs per suite run give the same state in the interpreter, the block cache and the ARM64 code.

## Recompiler

Every arithmetic, logical, shift, shuffle, compare, estimate, conversion and double precision instruction has a NEON form. Loops that branch to their own start stay in host registers between passes. What still calls a handler: channel instructions that may stall, `stop`, interrupts and moves to special registers.

A block is found again by its content. Task systems copy the same few programs into the local store over and over; earlier versions took each copy for new code, ran it in the interpreter eight times and translated it again, and two programs with the same hash place evicted each other. That was the reason for the low shares below. Code that is different every time is still counted before it is translated.

| Program | Translated share of executed instructions, alpha.17 | alpha.18 |
| --- | ---: | ---: |
| CELL | 45 % | 83 % |
| SPURS | 70 % | 74 % (19,479 instructions in all) |
| SPURSJOBS | 91 % | 96 % |
| GAMEENGINE | 63 % | 97 % |
| marsjq, MARS job queue of PSL1GHT | not measured | 95 % |
| mars_schedule, 24 tasks on 1 to 6 SPUs | not measured | 91 % |
| spumars, 18 MARS tests | not measured | 82 % |

Both columns use the corrected counter. A block that left half way, at a channel that had to wait, used to count all its instructions as translated, which gave impossible totals above 100 %.

## Pending

Isolated mode, SPU profiling channels, regions over several blocks.
