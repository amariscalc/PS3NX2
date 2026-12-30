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

Settings are in `config.ini`, those of one title in `config/<title>.ini` with only the differences.
