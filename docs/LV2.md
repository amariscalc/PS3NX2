# LV2 and system modules

System calls enter through `source/guest.c` and go to `threads.inc`, `sync.inc`, `queue.inc`, `events.inc`, `memory.inc`, `spu_threads.inc` and `vfs.c`. Library functions have a private number and use the same path, so the trace of a report shows both.

`tools/gen_hle.py` is the only list of library functions. It derives every NID from the name, classifies it as complete, partial, not implemented or not compatible, and generates the tables of the emulator and [HLE.md](HLE.md). A function without an implementation is linked to a trap that stops the title and reports module, name, NID and caller. Nothing returns success without doing the work.

To see what a program you own needs, without running it:

```bash
bash disc-info.sh /path/to/BLUS30099.ELF --deps
bash disc-info.sh /path/to/game.iso --deps
```

The report lists segments, every import with its state, imports per area, exports, the system calls found in the code, SPU programs inside, and the modules and paths named in the data. With a file name after `--deps` it also writes JSON.

## System modules

`cellSysmoduleLoadModule` answers from one table. Modules PS3NX2 implements are marked as loaded. The others need a real PRX, already decrypted, under `dev_flash/sys/external` on the SD card, taken by you from your own console. With the setting *Módulos de sistema: Tu firmware*, such a copy also replaces the built-in version of a module: its exports are bound first, and functions it lacks stay with the host. The report says where each module came from. A module that is neither returns an error to the title.

## Memory

Regions are committed when they are mapped. Shared blocks keep their contents while unmapped and may appear at several addresses. Containers have their own budget. Self-modifying code is tracked by guest address: code written through one view of a shared block and run through another is not noticed.

Known limits: PPU threads take turns on one host thread, no interrupt threads, no process-shared objects between processes.
