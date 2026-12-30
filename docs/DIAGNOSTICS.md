# Diagnostics

Every run writes `last-run.txt`, and `last-run.json` with the same facts for tools, to `sdmc:/switch/PS3NX2/`: version, commit, settings, why the run ended, loader, unresolved imports with names, PPU and SPU counters, registers, threads, SPU groups and DMA, RSX counters and unsupported features, audio, memory and the last 48 calls. The *Informe* section of Aurora shows the last one.

| `reason` | What happened |
| --- | --- |
| `guest exited` | The program ended by itself |
| `missing import` | It called a function that is not implemented. Name and caller follow |
| `watchdog: no activity` | No call, frame, DMA or RSX packet during the time chosen in the settings |
| `every guest thread waits ...` | Deadlock |
| texts about RSX or SPU | The first unsupported feature or invalid operation of that unit |

`status/<title>.txt` keeps how far the last run of each title got: rejected, loads, boots, shows frames, draws with RSX or finishes. Aurora colors titles with it. It is an observation, not a compatibility promise.

## History and export

`history/` keeps the reports of the last 30 runs. **X** in *Informe* writes the selected one with the performance log, the settings and the GPU log to one text file in `export/`. `status/<title>.txt` holds runs, time played, last result, favorite and the state you give a title by hand; *Jugable* can only be set by you.

## Performance

The section *Rendimiento* and the complete overlay show FPS, frame time, PPU speed and translated share, activity of PPU, SPU, RSX and audio threads, draws, shaders, JIT blocks, memory, audio delay, internal resolution and presentation path. The numbers come from the same counters as the report.

Settings are in `config.ini`, those of one title in `config/<title>.ini` with only the differences.
