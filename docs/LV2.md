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

## Network

`net.inc` maps LV2 sockets (700 to 716) and sys_net on sockets of the host. Without the setting *Red*, a title only reaches programs on the same console: any other address answers `ENETUNREACH`. A call that blocks parks its thread and the others go on. `cellNetCtl` and sceNp always report a console without connection to PSN: there is no account and none is imitated.

## Files

The sys_fs calls, transfers at an offset and asynchronous transfers. The completion function of an asynchronous transfer runs on a guest thread of its own, as titles expect.

## Trophies

`trophy.c` reads TROPHY.TRP and its configuration, `trophy.inc` implements sceNpTrophy. A set is installed under `dev_hdd0/home/00000001/trophy/<set>` with its texts and icons. What the player unlocked is kept in `UNLOCKED.DAT`, a format of this project: it is not a console trophy record and cannot be synchronized with one.

## What has no implementation because nothing describes it

cellSync2, cellResc, cellFont beyond its queries, cellFiber, SPURS job queues, queues and semaphores are placeholders in RPCS3 as well, and no public description of their behaviour was found. They stop the title with their name instead of returning success. Your own firmware modules can provide them, see above.

Known limits: no interrupt threads, no process-shared objects between processes.
