# PS3NX2

Experimental native PlayStation 3 emulation research for Nintendo Switch 2, by **@amariscalc**.

## Aurora library

![Aurora hbmenu icon](assets/icon.jpg)

The 0.5.0-alpha.3 preview scans up to 64 entries under `sdmc:/switch/PS3NX2/`. Place loose ELF files there or under `homebrew/`. Press Minus to rescan. Disc layouts use `games/<folder>/PS3_GAME/` with optional PARAM.SFO and ICON0.PNG. Only USRDIR/BOOT.ELF is attempted. A metadata-only card cannot launch a game. The existing static ELF limits still apply.

Select **Aurora Lab** and press A to run the bundled example. The guest opens /dev_bdvd/PS3_GAME/USRDIR/AURORA.DAT, seeks past eight bytes, reads four bytes and closes the file. Expect exit 83 in 34 steps. The test data is generated in games/AuroraLab on each packaging run. Preserve any user files before replacing the SD directory.

The read-only VFS implements parts of LV2 calls 801, 802, 804 and 818. Disc access is scoped to the selected PS3_GAME folder. Virtual /dev_hdd0 and /dev_usb000 map to their namesake directories under the app root. Limits are eight simultaneous files and 16 MiB of reads per run. Use plain SD directories without symlinks. The loader inspects the PRX parameter segment of mapped PPC64 ELFs, reports unresolved function imports and stops before execution. PRX relocation and NID linking are not implemented.

PNG decoding uses [stb_image](https://github.com/nothings/stb/blob/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_image.h), included with its license. Cover inputs are limited to 2 MiB and 1024 pixels per axis.

## PPU and RawSPU

Select **SPUDMA.ELF** in Aurora and press A. The PPU creates RawSPU 0, uploads a program to its local store and sends the input address through the inbound mailbox. The SPU reads four big-endian words, adds seven to each, writes the vector back and acknowledges through the outbound mailbox. The PPU checks all four words and the reply before exiting. Expected output is exit 42, 34 SPU instructions, 16 bytes each way and 1/1 mailbox messages. See last-run.txt for both processors' final PCs.

This is a cooperative single-context model with up to 16 SPU instructions per PPU tick. It implements a subset of LV2 calls 169, 160 and 161, word MMIO, mailbox stalls and synchronous aligned MFC GET/PUT up to 16 KiB. No asynchronous DMA, interrupts, thread groups or cycle timing. It uses the pinned RPCS3 opcode definitions and a local interpreter.

## Aurora preview

The opening, typography, northern lights and sidebar are adapted from [NUPlay Aurora](https://github.com/amariscalc/NUPlay/tree/5799a7400b24a08c909fe0b318abfe0fb8a8a7dc/source/v29). See [credits and font licenses](docs/aurora/NOTICE.txt). The launcher uses a linear framebuffer. Drako3D sessions still run independently on the next launch.

Press any button after 0.6 seconds to skip the opening. Use up/down for Library, Diagnostics or Graphics, left/right to select and A to launch. ZL runs the selected ELF, ZR tests the SPU, X tests the loader and B checks the system. R schedules presentation, Y schedules a GPU copy and + exits. Diagnostics include the PPU test. Runtime UAM2 compilation remains optional.

## Experimental runtime

With the existing `ounce-devkit-ps3nx2:uam2` image and initialized RPCS3 and Drako3D submodules, run `bash package-050.sh` from WSL. It uses a separate Clang container to cross-compile one freestanding C function and verifies its return value with the local interpreter before building the NRO. Copy the contents of `release-050/switch/PS3NX2` to `sdmc:/switch/PS3NX2` after backing up any files with matching names.

Use left/right on the D-pad to select a file and ZL to run. The list also includes disc folders. Each run replaces last-run.txt in the same directory.

| Program | Expected LV2 exit | Exercises |
| --- | ---: | --- |
| Aurora Lab | 83 | Disc metadata, file seek and read |
| BOOT.ELF | 42 | TOC, stack, loop and TTY |
| CDEMO.ELF | 73 | Clang-generated PPC64 leaf function with a custom startup stub |
| SPUDMA.ELF | 42 | RawSPU, DMA and mailbox validation |
| MEMORY.ELF | 73 | Allocate 64 KiB, store and load a word, free and compare available memory |

The CPU core adds selected integer, single-precision and vector operations. Floating point uses host rounding without FPSCR emulation. The VMX subset handles aligned vector block transfers, XOR and wrapping byte addition. The graphics test still runs independently of the PPU. Press ZR to run an isolated SPU test with 256 KiB of local storage using the pinned RPCS3 opcode fields. It covers ILA, AI, A, STQD, LQD and a test stop code. Full scheduling, asynchronous DMA, general C runtime, PSL1GHT library services and RSX commands remain unimplemented.

## Boot a freestanding PPU ELF

Select BOOT.ELF and press **ZL** to load it. Run `python3 tools/demo.py BOOT.ELF` to generate the original test executable. Copy it alongside PS3NX2.nro in that SD directory. Keep a backup of any existing BOOT.ELF. The example uses a PPU descriptor, TOC-relative data, a stack frame, a counted loop, TTY output and process exit. Expect 33 instructions and exit code 42.

The loader accepts static, big-endian PPC64 ELF64 images with up to 32 program headers. CELL_LV2 images use a pair of 32-bit words for the entry and TOC. Direct-entry images with a generic OS ABI also work. The current model uses 32 MiB including a 1 MiB stack reserve plus a separate 16 MiB guest heap, a 16 MiB file limit and one million instructions per run. It models parts of LV2 calls 1, 22, 348, 349, 352 and 403. Heap accounting does not enforce page permissions. Unsupported instructions and calls stop the interpreter and report the guest PC. There is no dynamic linking, SELF loading, SPU execution or game support.

## GPU presentation experiment

Run the build script inside the devkit container after applying the trace patch below. With the UAM2 CLI on PATH it compiles the original vertex and fragment shaders and embeds them in the executable. The script requires uam2 by default. Set USE_SHADERS=0 explicitly for color bars. Build the compiler image using `docker build -t ounce-devkit-ps3nx2:uam2 docker` from the repository root. This keeps the original :latest image and the Switch 1 uam command. The first build downloads the pinned UAM2 source and its Mesa dependency.

Press **R**, then **+**, then relaunch. Check for a gradient triangle or three color bars for about six seconds. The GPU session skips consoleInit and returns to hbmenu. A successful submission alone cannot confirm a visible frame. The latest R or Y selection replaces the pending request.

## Current status

A small native homebrew frontend and a portable, experimental PowerPC PPU instruction interpreter. The interpreter runs external freestanding ELF programs and embedded checks, uses big-endian bounded guest memory, and stops on unsupported instructions or an instruction budget. A runtime diagnostic checks the host ABI, bounded heap allocation, 64-bit C atomics, monotonic clock and POSIX thread creation/join. The default native build compiles RPCS3's original PowerPC opcode bitfields and 131,072-entry lookup table directly into the experimental interpreter. Optional adapters implement a bounded Drako3D GPU buffer transfer/readback and a UAM2 runtime SPIR-V-to-DKSH compilation test. The complete RPCS3 emulation core, RSX renderer and PS3 firmware/game execution are not implemented.

## Building

Initialize the pinned dependencies, then use devkitPro with [ounce-devkit](https://github.com/ouncebrew/ounce-devkit) and libounce installed, or the local Docker image named `ounce-devkit`.

```bash
git submodule sync --recursive
git submodule update --init --recursive
bash switch2.sh 2>&1 | tee build-ps3nx2.log
```

Expected output: `PS3NX2.nro`. Run through your existing homebrew environment. Choose PPU in Diagnostics to check the RPCS3 encoder and run the synthetic PPU test; **X** tests the ELF loader followed by interpretation; **B** runs the runtime diagnostic; **+** exits. The diagnostic only uses ordinary application memory and reports lock-free atomics separately from functional success.

To include the experimental Drako3D device probe and statically build the upstream debug library for Switch 2, run:

```bash
git -C third_party/drako3d apply ../../docs/ampere-trace.patch
bash build-gpu.sh
```

Apply the patch once per fresh checkout. Press **Y** to schedule a single GPU copy and **+** to exit. Launch again for a silent 64 KiB copy and readback without a text console. After it returns to hbmenu, reopen to see the result. The request is removed before the test starts. An incomplete result means the test did not record completion. See sdmc:/PS3NX2-gpu.log for details. To enable UAM2 as well, first build the pinned runtime library as described in [docs/UAM2.md](docs/UAM2.md), then run `bash switch2.sh WITH_DRAKO3D=1 WITH_UAM2=1`. Press **L** to compile the synthetic compute shader to DKSH. For troubleshooting, use `bash switch2.sh WITH_RPCS3=0` to compile the original standalone interpreter.

The portable components can be tested independently on a 64-bit little-endian POSIX host with C11 and C++23 compilers:

```bash
WITH_RPCS3=1 bash test-host.sh
```

## Architecture

- `source/main.c` — Switch 2 presentation and input
- `source/ppu.c`, `include/ppu.h` — tiny portable interpreter and guest-memory access
- `source/rpcs3_ppu.cpp`, `include/rpcs3_ppu.h` — upstream RPCS3 opcode-field and instruction lookup bridge with C ABI
- `source/drako_transfer.c`, `include/drako_transfer.h` — experimental synchronous GPU transfer adapter
- `source/rpcs3_platform.cpp`, `source/rpcs3_platform_tid.c` — minimal range-error and thread-ID dependencies of the upstream lookup table
- `source/uam2_shader.c`, `source/dksh_validate.c` — optional runtime shader compiler test and container-layout checks
- `third_party/` — pinned RPCS3, Drako3D and UAM2 sources
- `source/elf64.c`, `include/elf64.h` — bounded static PPC64 ELF importer with direct and descriptor entry points
- `source/guest.c` — isolated PPU execution and minimal LV2 handlers
- `source/platform_probe.c`, `include/platform_probe.h` — portable runtime capability checks
- `tests/test_ppu.c`, `tests/test_platform.c` — host regression tests
- `docs/PORTING.md` — engineering checkpoints for upstream integration

The first target is correctness of deterministic CPU tests; SPUs, PS3 system calls, GPU emulation, shader translation and FSR are not implemented. Host compilation does not validate the native GPU, runtime shader compiler or NRO build. No firmware, game data, keys, or telemetry are included.

References: [RPCS3](https://github.com/RPCS3/rpcs3), [PS5SX3](https://github.com/Swordpdf/PS5SX3), [libounce](https://github.com/ouncebrew/libounce). Credits to their contributors. Original PS3NX2 source remains MIT-licensed. Preserve the upstream copyright and license notices; builds incorporating RPCS3 code must comply with its GPL-2.0 license, including applicable corresponding-source requirements for distribution. Drako3D and UAM2 retain their upstream licenses.
