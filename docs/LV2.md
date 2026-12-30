# LV2 and system modules

System calls enter through `source/guest.c` and go to `threads.inc`, `sync.inc`, `queue.inc`, `events.inc`, `memory.inc`, `spu_threads.inc` and `vfs.c`. Library functions have a private number and use the same path, so the trace of a report shows both.

`tools/gen_hle.py` is the only list of library functions. It derives every NID from the name, classifies it as complete, partial, not implemented or not compatible, and generates the tables of the emulator and [HLE.md](HLE.md). A function without an implementation is linked to a trap that stops the title and reports module, name, NID and caller. Nothing returns success without doing the work.

To see what a program you own needs, without running it:

```bash
bash disc-info.sh /path/to/BLUS30099.ELF --deps
bash disc-info.sh /path/to/game.iso --deps
```

Known limits: PPU threads share one host thread, thread priorities do not affect scheduling, no interrupt threads, no process-shared objects between processes.
