# Compatibility

## Programs that were not written for PS3NX2

[PSL1GHT](https://github.com/ps3dev/PSL1GHT) is the open development kit for the PS3. Its samples were written for the console by other people. `tools/build_psl1ght.sh` builds them from revision 24c95e3 with the open toolchain, without a change, and `tools/compat.py` runs them and compares verdict, frames, texts and sockets with `tests/compat/psl1ght.txt`. This is one run on a PC: **41 of 44 behave as listed.** The software renderer drew, FFmpeg decoded, real clock, SPU workers, RSX and audio threads and one PPU lane were on.

| Program | What it does | Result | Verdict | Frames | Audible blocks | PPU instructions | SPU instructions | RSX draws |
|---|---|---|---|---:|---:|---:|---:|---:|
| adectest | cellAdec: decodes AAC and measures the tone | OK | finishes | 0 | 0 | 294,728 | 0 | 0 |
| audiomixtest | Two streams mixed by an SPU program | OK | keeps running | 0 | 9817 | 928,358,703 | 977,542,803 | 0 |
| audiosync | cellAudio with its notify queue | OK | finishes | 0 | 926 | 10,328,444 | 0 | 0 |
| audiotest | cellAudio by polling | FAIL: missing text 'playOneBlock: 0, 8' | keeps running | 0 | 7 | 1,003,474,944 | 0 | 0 |
| avconftest | cellVideoOut gamma, audio input | OK | finishes | 0 | 0 | 14,968 | 0 | 0 |
| blitting | NV3062, NV3089 and NV308A copies | OK | finishes | 2076 | 0 | 69,239,114 | 0 | 0 |
| camera | PlayStation Eye, absent here | OK | finishes | 938 | 0 | 1,090,154,004 | 0 | 0 |
| debugtest | TTY | OK | finishes | 0 | 0 | 5,709 | 0 | 0 |
| echoserv | TCP server, answers a client of the test | FAIL: expected 'keeps running' | hang | 0 | 0 | 0 | 0 | 0 |
| gemsample | Move, absent here | OK | finishes | 1 | 0 | 83,935 | 0 | 0 |
| gemtest | Move, absent here | OK | finishes | 2 | 0 | 2,643,313 | 0 | 0 |
| httptest | Sockets, refused without the network setting | OK | finishes | 0 | 0 | 5,895 | 0 | 0 |
| kbtest | Keyboard ports over a TCP console | OK | finishes | 0 | 0 | 405,680 | 0 | 0 |
| mars_event_flag | MARS event flags between PPU and SPUs | OK | finishes | 0 | 0 | 699,999 | 491,030,335 | 0 |
| mars_host_queue | MARS queues between PPU and SPUs | OK | finishes | 0 | 0 | 327,659,023 | 663,533,970 | 0 |
| mars_host_wait | Waiting for MARS tasks | OK | finishes | 0 | 0 | 507,299,782 | 568,383,432 | 0 |
| mars_schedule | 24 MARS tasks on 1 to 6 SPUs | OK | finishes | 0 | 0 | 82,361,037 | 88,097,412 | 0 |
| mars_semaphore | MARS semaphores | OK | finishes | 0 | 0 | 960,290 | 1,757,612,181 | 0 |
| mars_yield | MARS context switches | OK | finishes | 0 | 0 | 3,501,726 | 707,417,756 | 0 |
| marsjq | MARS job queue | OK | finishes | 0 | 0 | 215,760,940 | 408,227,103 | 0 |
| msgdialog | cellMsgDialog, answered by the test | OK | finishes | 3 | 0 | 12,335 | 0 | 0 |
| networktest | Sockets | OK | finishes | 0 | 0 | 16,702 | 0 | 0 |
| osk | On-screen keyboard, typed by the test | OK | finishes | 3 | 0 | 17,617 | 0 | 0 |
| padtest | Controller ports over a TCP console | OK | finishes | 0 | 0 | 23,742 | 0 | 0 |
| prxload | Loads a PRX module and calls it | OK | finishes | 0 | 0 | 33,118 | 0 | 0 |
| rsxtest | Textured geometry with a lit shader | OK | finishes | 254 | 0 | 15,384,595 | 0 | 762 |
| rsxtest_bump | Normal mapping | OK | finishes | 89 | 0 | 179,427,130 | 0 | 890 |
| rsxtest_cgc | Compiles Cg on the PPU while running, draws with it | OK | finishes | 354 | 0 | 297,688,407 | 0 | 1,062 |
| rsxtest_dl | Display lists | OK | finishes | 271 | 0 | 10,118,365 | 0 | 810 |
| rsxtest_flip | Queued flips | OK | finishes | 325 | 0 | 7,091,587 | 0 | 648 |
| rsxtest_spu | Vertices written by an SPU | OK | finishes | 184 | 0 | 6,754,561 | 1,730,392,255 | 368 |
| rsxtest_tile | Tiled surfaces | OK | finishes | 307 | 0 | 6,694,158 | 0 | 612 |
| rsxtest_userbuf | Own command buffers | OK | finishes | 0 | 0 | 179,403 | 0 | 0 |
| rsxtest_vpconst | Vertex constants, checks itself | OK | finishes | 853 | 0 | 8,030,189 | 0 | 6,824 |
| rsxtimestamp | 1,800 flips with RSX time stamps | OK | finishes | 1800 | 0 | 8,895,506 | 0 | 0 |
| spuchain | A chain of SPU threads | OK | finishes | 0 | 0 | 248,103 | 2,275 | 0 |
| spudma | SPU DMA | OK | finishes | 0 | 0 | 758,618 | 335 | 0 |
| spumars | 18 MARS self tests | OK | finishes | 0 | 0 | 221,306 | 361,228 | 0 |
| spuparallel | Six SPUs, signals | FAIL: expected 'finishes' | keeps running | 0 | 0 | 1,105,625,088 | 2,196 | 0 |
| spurs | SPURS instance | OK | finishes | 0 | 0 | 54,515 | 0 | 0 |
| sputest | Raw SPU | OK | finishes | 0 | 0 | 16,337 | 648 | 0 |
| sputhread | SPU thread group | OK | finishes | 0 | 0 | 9,259 | 225 | 0 |
| threadtest | PPU threads, mutexes, conditions | OK | finishes | 0 | 0 | 1,054,537,535 | 0 | 0 |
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
