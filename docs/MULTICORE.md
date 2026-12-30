# Threads of the emulator

One guest session is spread over up to four kinds of host threads. The setting *Núcleos* chooses how many; *Un hilo, repetible* keeps everything on the emulation thread and is the reference for all tests.

```mermaid
flowchart LR
  E["Emulation thread<br/>PPU threads, LV2, library calls"] -- runnable SPUs --> C["SPU workers<br/>1 to 4"]
  E -- PUT pointer, held state --> R["RSX thread<br/>FIFO, drawing, presentation"]
  R -- notes: flips, user interrupts, GET --> E
  C -- mailboxes, events, stop codes --> E
  E -- ring buffers in guest memory --> A["Audio thread<br/>mixer clock, output"]
  A -- notify events --> E
  R -- parallel bands --> P["Compute pool<br/>software RSX only"]
```

| Part | File | Rules |
| --- | --- | --- |
| Threads, priorities, core mask | `platform.c` | The console version reads the allowed cores with `svcGetInfo` and puts audio above RSX and SPU, computation below |
| SPU workers | `crew.inc` | All workers take from one set of runnable SPUs, so an idle worker always finds work and there is nothing to steal. An SPU runs slices; between slices any worker may continue it |
| RSX | `engine.inc` | Owns the RSX state while it runs. At most two frames may be in flight, then the title waits, as with a real flip queue |
| Audio | `audio.inc`, `audio_sink.c` | Mixes on its own clock. The output rate follows the device within 0.5 % and gaps fade in and out |

## Guest PPU threads

They share the emulation thread. Each turn is a quantum of 4,096 instructions; a thread that is more urgent than every other ready thread gets up to sixteen turns in a row. Running two guest PPU threads at the same time would match the console's two hardware threads and is not done.

## Shared state

- **Guest memory** is shared without copies. Guest `lwsync`, `sync` and `eieio` are host barriers in every engine, and MFC fences and barriers are too.
- **Reservations.** `lwarx`/`stwcx.` compare the value that was loaded and swap with a host compare-and-swap. SPU line commands take a lock for the 128-byte line and compare the whole line. A value that changes and changes back between both instructions is therefore not noticed. The architecture allows a conditional store to fail without reason; it does not allow this one, and no lab or title code seen so far depends on it.
- **Code pages** carry versions. A store into a page with decoded code raises its version, and every engine checks it before a block runs.
- **Memory that goes away** (`sys_memory_free`, unmapping, unloading a module) first holds the workers and the RSX.
- **Shutdown** drains the RSX, stops workers between slices and joins every thread before memory is released.

## Locks

`HostLock` spins briefly, then sleeps, and knows its owner. The order is: crew, SPU, RSX, mixer, output, memory line. A lock is never held while guest code runs.

## Checks

`tests/test_threads.c` runs a program serially and then with one to four workers, the RSX thread and the audio thread. It compares the exit code, the console output and the hash of **every frame**. The full suite adds the laboratories with real clocks, and ThreadSanitizer over the same runs. The races it may ignore are listed in `tests/tsan.supp`: they are accesses of guest programs to guest memory, which the console does not order either.

The serial mode detects a guest deadlock at once. With threads, *Detectar bloqueos* stops a title that makes no call, frame, transfer or RSX packet for the chosen time.
