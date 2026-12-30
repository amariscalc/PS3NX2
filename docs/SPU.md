# SPU

`source/spu.c` and `spu_ops.inc` implement the SPU instruction set, `spu_tables.inc` holds the estimate tables from RPCS3 (GPL-2.0). `spu_cache.c` decodes blocks and `spu_jit.c` recompiles them to ARM64 with NEON registers. Translated blocks are shared by every SPU that runs the same bytes.

- 256 KiB local store, channels, both mailbox directions, signal registers in OR and overwrite mode, decrementer and events.
- MFC queue of 16 commands: GET, PUT, fences, barriers, list commands with stall-and-notify, GETLLAR, PUTLLC, PUTLLUC and PUTQLLUC. A store by anyone else to a reserved line clears the reservation.
- RawSPU (`raw_spu.c`) and LV2 thread groups (`spu_threads.inc`): images, arguments, event queues and ports, group exit, join, suspension, priorities.
- All SPUs run on the emulation thread in turns. This is deterministic and safe, and it does not use the other cores yet.

## Checks

RPCS3's own interpreter is compiled as the reference: 148 opcodes, 37,888 cases, no mismatch. 2,208 results of the reciprocal estimate interpolation are accepted with a difference of one unit in the last place. 3,000 random programs give the same state in the interpreter, the block cache and the ARM64 code.

## Pending

One host thread per SPU, isolated mode, SPU profiling channels. Translation covers about 45 to 70 % of the instructions executed by the laboratories; the rest calls handlers.
