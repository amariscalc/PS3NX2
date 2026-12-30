# Compatibility

## Programs that were not written for PS3NX2

[PSL1GHT](https://github.com/ps3dev/PSL1GHT) is the open development kit for the PS3. Its samples were written for the console by other people. `tools/build_psl1ght.sh` builds them from revision 24c95e3 with the open toolchain, without a change, and `tools/compat.py` runs them and compares verdict, frames, texts and sockets with `tests/compat/psl1ght.txt`. This is one run on a PC: **44 of 44 behave as listed.** The software renderer drew, FFmpeg decoded, real clock, SPU workers, RSX and audio threads and one PPU lane were on.

| Program | What it does | Result | Verdict | Frames | Audible blocks | PPU instructions | SPU instructions | RSX draws |
|---|---|---|---|---:|---:|---:|---:|---:|
| adectest | cellAdec: decodes AAC and measures the tone | OK | finishes | 0 | 0 | 294,728 | 0 | 0 |
| audiomixtest | Two streams mixed by an SPU program | OK | keeps running | 0 | 9818 | 928,353,424 | 980,094,630 | 0 |
| audiosync | cellAudio with its notify queue | OK | finishes | 0 | 934 | 10,328,444 | 0 | 0 |
| audiotest | cellAudio by polling | OK | keeps running | 0 | 7 | 975,384,576 | 0 | 0 |
| avconftest | cellVideoOut gamma, audio input | OK | finishes | 0 | 0 | 14,968 | 0 | 0 |
| blitting | NV3062, NV3089 and NV308A copies | OK | finishes | 1705 | 0 | 57,219,566 | 0 | 0 |
| camera | PlayStation Eye, absent here | OK | finishes | 825 | 0 | 958,701,630 | 0 | 0 |
| debugtest | TTY | OK | finishes | 0 | 0 | 5,709 | 0 | 0 |
| echoserv | TCP server, answers a client of the test | OK | keeps running | 0 | 0 | 17,769 | 0 | 0 |
| gemsample | Move, absent here | OK | finishes | 1 | 0 | 83,807 | 0 | 0 |
| gemtest | Move, absent here | OK | finishes | 2 | 0 | 2,643,733 | 0 | 0 |
| httptest | Sockets, refused without the network setting | OK | finishes | 0 | 0 | 5,895 | 0 | 0 |
| kbtest | Keyboard ports over a TCP console | OK | finishes | 0 | 0 | 405,665 | 0 | 0 |
| mars_event_flag | MARS event flags between PPU and SPUs | OK | finishes | 0 | 0 | 352,178 | 495,539,417 | 0 |
| mars_host_queue | MARS queues between PPU and SPUs | OK | finishes | 0 | 0 | 322,770,818 | 660,185,584 | 0 |
| mars_host_wait | Waiting for MARS tasks | OK | finishes | 0 | 0 | 551,547,215 | 532,315,762 | 0 |
| mars_schedule | 24 MARS tasks on 1 to 6 SPUs | OK | finishes | 0 | 0 | 76,091,465 | 88,336,731 | 0 |
| mars_semaphore | MARS semaphores | OK | finishes | 0 | 0 | 634,943 | 1,731,936,705 | 0 |
| mars_yield | MARS context switches | OK | finishes | 0 | 0 | 1,137,345 | 707,233,028 | 0 |
| marsjq | MARS job queue | OK | finishes | 0 | 0 | 233,225,990 | 431,315,488 | 0 |
| msgdialog | cellMsgDialog, answered by the test | OK | finishes | 3 | 0 | 12,506 | 0 | 0 |
| networktest | Sockets | OK | finishes | 0 | 0 | 16,702 | 0 | 0 |
| osk | On-screen keyboard, typed by the test | OK | finishes | 3 | 0 | 17,660 | 0 | 0 |
| padtest | Controller ports over a TCP console | OK | finishes | 0 | 0 | 23,726 | 0 | 0 |
| prxload | Loads a PRX module and calls it | OK | finishes | 0 | 0 | 33,118 | 0 | 0 |
| rsxtest | Textured geometry with a lit shader | OK | finishes | 239 | 0 | 15,037,163 | 0 | 717 |
| rsxtest_bump | Normal mapping | OK | finishes | 83 | 0 | 179,026,612 | 0 | 830 |
| rsxtest_cgc | Compiles Cg on the PPU while running, draws with it | OK | finishes | 372 | 0 | 298,578,082 | 0 | 1,116 |
| rsxtest_dl | Display lists | OK | finishes | 284 | 0 | 10,519,911 | 0 | 849 |
| rsxtest_flip | Queued flips | OK | finishes | 323 | 0 | 6,956,527 | 0 | 644 |
| rsxtest_spu | Vertices written by an SPU | OK | finishes | 193 | 0 | 7,106,441 | 1,850,867,903 | 386 |
| rsxtest_tile | Tiled surfaces | OK | finishes | 290 | 0 | 6,412,489 | 0 | 578 |
| rsxtest_userbuf | Own command buffers | OK | finishes | 0 | 0 | 179,403 | 0 | 0 |
| rsxtest_vpconst | Vertex constants, checks itself | OK | finishes | 783 | 0 | 7,583,363 | 0 | 6,264 |
| rsxtimestamp | 1,800 flips with RSX time stamps | OK | finishes | 1800 | 0 | 9,362,140 | 0 | 0 |
| spuchain | A chain of SPU threads | OK | finishes | 0 | 0 | 116,391 | 2,275 | 0 |
| spudma | SPU DMA | OK | finishes | 0 | 0 | 65,975 | 335 | 0 |
| spumars | 18 MARS self tests | OK | finishes | 0 | 0 | 216,664 | 386,396 | 0 |
| spuparallel | Six SPUs, signals | OK | finishes | 0 | 0 | 107,644 | 2,196 | 0 |
| spurs | SPURS instance | OK | finishes | 0 | 0 | 54,515 | 0 | 0 |
| sputest | Raw SPU | OK | finishes | 0 | 0 | 18,513 | 648 | 0 |
| sputhread | SPU thread group | OK | finishes | 0 | 0 | 9,259 | 225 | 0 |
| threadtest | PPU threads, mutexes, conditions | OK | finishes | 0 | 0 | 1,110,528,975 | 0 | 0 |
| vdectest | cellVdec: decodes H.264 and checks order, size and stream header | OK | finishes | 0 | 0 | 105,157 | 0 | 0 |

Notes:

- *audiotest* reads the index of the audio hardware once: the compiler moves its plain load out of the loop, and it waits for ever after seven blocks. The generated code shows it. This is the behaviour of the program.
- *spuparallel* waits for a plain word of memory with an empty loop that ends up without a load. It ends only when the SPUs answer before the PPU looks for the first time. Both outcomes are accepted.
- *camera*, *gemsample*, *gemtest*: the console of the emulator has no camera and no Move controller. The programs take their own path for that case.
- Samples that need libraries outside of PSL1GHT (SDL, cairo, zip) are not built. *cairo* and *videoTest* among them.

What the samples uncovered and is fixed in this version: thread storage that was set too late, raw SPU entry points, DMA across separately allocated blocks, a reservation that missed a value changed twice, flips that must queue, a default command buffer that must only restore its pointer, clears without a surface, time spent in the display library, dialogs that were asked once, titles that could not be closed while every thread slept, and a false deadlock with SPU workers.

## Commercial titles

None has been run. The first reference is FIFA Street 3 (BLUS30099). Its executable is encrypted, PS3NX2 has no keys, and no decrypted copy was available, so nothing is known beyond the contents of an image. `disc-info.sh --deps` makes the report of imports and system calls once you provide yours.

## Local records

Aurora keeps one record per title on your console: detected, loadable, boot, initialization, intro, menu, in game, playable. The emulator sets at most *initialization*, from what the run proved: segments and imports loaded, instructions executed, display opened. *Intro* and everything after it is only ever set by you. A record carries version, commit, settings, date, frames, memory and the first error. Records can be exported to one file; imported ones are shown beside yours and never replace them.
