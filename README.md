<p align="center"><img src="assets/banner.svg" alt="PS3NX2 Aurora" width="100%"></p>

<p align="center"><strong>Nintendo Switch 2 homebrew</strong> · 0.5.0-alpha.3 · <a href="https://github.com/amariscalc">@amariscalc</a></p>
<p align="center"><a href="#current-capabilities">Capabilities</a> · <a href="#quick-start">Quick start</a> · <a href="#controls">Controls</a> · <a href="#validation">Validation</a> · <a href="#build">Build</a> · <a href="#architecture">Architecture</a></p>

**PS3NX2 Aurora** is an experimental native PlayStation 3 emulation research project for Nintendo Switch 2. It combines a graphical ELF library with a bounded PowerPC interpreter, selected RPCS3 opcode definitions, experimental RawSPU execution and native GPU diagnostics. It is not a complete RPCS3 port and cannot currently run commercial PS3 games.

## Current capabilities

| Component | Current implementation |
| --- | --- |
| Aurora | Animated opening, sidebar, library, diagnostics, graphics, PNG covers and disc metadata |
| PPU | Selected integer, floating-point and VMX instructions; static PPC64 ELF execution |
| SPU | One cooperative RawSPU context, mailbox and synchronous aligned MFC GET/PUT |
| LV2 | Selected process, memory, TTY, RawSPU and read-only filesystem calls |
| ELF | Big-endian ELF64, direct or descriptor entry, PRX import inspection |
| Storage | Scoped read-only VFS, file open/read/seek/close |
| Graphics | Independent Drako3D transfer and presentation tests; optional UAM2 shader compilation |

<p align="center"><img src="assets/icon.jpg" width="180" alt="Current PS3NX2 homebrew icon"></p>

## Quick start

Build and package using the instructions below. Back up existing files before copying the contents of `release-050/switch/PS3NX2` to `sdmc:/switch/PS3NX2`. Launch PS3NX2.nro through your existing homebrew environment.

Aurora scans up to 64 entries in the application directory, including loose ELF files, `homebrew/` and disc folders under `games/<folder>/PS3_GAME/`. Disc metadata may include PARAM.SFO and ICON0.PNG. Only USRDIR/BOOT.ELF is attempted; metadata-only cards are not runnable.

## Controls

| Input | Action |
| --- | --- |
| D-pad | Navigate tabs and select entries |
| A / ZL | Run selected ELF |
| Minus | Rescan library |
| ZR | SPU diagnostic |
| X / B | Loader / runtime diagnostics |
| R / Y | Schedule GPU presentation / copy test |
| L | Optional UAM2 shader diagnostic |
| Plus | Exit |

GPU tests run independently on the next launch. Press any button after 0.6 seconds to skip the opening.

## Validation

These are expected results for bundled deterministic programs, not a claim that every test has been rerun on hardware for this revision.

| Program | Expected exit | Coverage |
| --- | ---: | --- |
| BOOT.ELF | 42 | PPU, TOC, stack, loop and TTY (33 instructions) |
| CDEMO.ELF | 73 | Clang-generated PPC64 function |
| MEMORY.ELF | 73 | Guest allocation, access and release |
| SPUDMA.ELF | 42 | RawSPU, DMA and mailbox (34 SPU instructions) |
| Aurora Lab | 83 | Disc VFS seek/read (34 steps) |

Execution reports are written to last-run.txt. GPU diagnostics use sdmc:/PS3NX2-gpu.log.

## Build

```bash
git submodule sync --recursive
git submodule update --init --recursive
bash switch2.sh
```

For the packaged Aurora build with the existing Docker toolchain:

```bash
docker build -t ounce-devkit-ps3nx2:uam2 docker
bash package-050.sh
```

The GPU build requires the trace patch applied once to a fresh Drako3D checkout:

```bash
git -C third_party/drako3d apply ../../docs/ampere-trace.patch
bash build-gpu.sh
```

See [UAM2 setup](docs/UAM2.md) for optional runtime compilation. Host regression tests:

```bash
WITH_RPCS3=1 bash test-host.sh
```

Host tests do not establish native GPU or NRO compatibility. The repository includes a [host Aurora preview renderer](tests/preview_aurora.c).

## Architecture

| Source | Responsibility |
| --- | --- |
| source/aurora.c, source/catalog.c | UI and library |
| source/ppu.c, source/rpcs3_ppu.cpp | PPU interpreter and RPCS3 opcode bridge |
| source/rpcs3_spu.cpp | Experimental RawSPU interpreter |
| source/guest.c, source/elf64.c | Guest execution, LV2 and ELF loading |
| source/vfs.c | Read-only virtual filesystem |
| source/present.c, source/drako_transfer.c | Native GPU diagnostics |
| source/uam2_shader.c | Optional shader compiler |

## Current limitations

Guest memory is bounded to 32 MiB plus a 16 MiB heap; the interpreter stops after one million instructions or on unsupported operations. ELF files are limited to 16 MiB. PRX imports are inspected but not linked. SELF loading, full LV2 scheduling, asynchronous DMA, SPU thread groups, general PSL1GHT services, RSX command emulation, audio and commercial game execution are not implemented. Graphics diagnostics are independent of guest execution. VFS access is read-only, with eight simultaneous files and a 16 MiB read budget per run.

## Credits and licensing

Created by **[@amariscalc](https://github.com/amariscalc)**. Aurora UI adapted from [NUPlay Aurora](https://github.com/amariscalc/NUPlay/tree/5799a7400b24a08c909fe0b318abfe0fb8a8a7dc/source/v29); see [credits and font licenses](docs/aurora/NOTICE.txt).

Thanks to [RPCS3](https://github.com/RPCS3/rpcs3), [PS5SX3](https://github.com/Swordpdf/PS5SX3), [libounce](https://github.com/ouncebrew/libounce), Drako3D, UAM2 and [stb_image](https://github.com/nothings/stb).

Original PS3NX2 code is MIT-licensed. Builds incorporating RPCS3 code must comply with GPL-2.0 and applicable corresponding-source requirements. Other dependencies retain their upstream licenses. No firmware, game data, keys or telemetry are included.
