# Porting roadmap

## Strategy
PS5SX3's separate platform layer is a useful architectural reference, not a direct build target. RPCS3 supports a different set of host operating systems and the PS5 uses x86-64, whereas the Switch 2 target is AArch64. Evaluate RPCS3's portable ARM64 code first. Keep Switch 2 UI and services separate from the emulation core.

## Acceptance checkpoints
1. Host interpreter tests and bounded guest-memory checks pass. The synthetic PPU program must return 42.
2. Build the NRO with libounce and verify it starts, accepts input, and returns to the loader.
3. Establish a robust guest memory abstraction and expand documented PowerPC instruction coverage, with an independent test oracle.
4. Evaluate a headless RPCS3 core build using a dedicated Switch 2 platform target. Track C++ toolchain, dependencies, supported memory APIs, guest exception semantics and threading. Do not select the PS5-specific runtime.
5. Establish OunceVK surface/device/feature compatibility before porting RSX rendering; use conservative resolution settings only once rendering works.
6. Implement guest SPU behavior and PS3 system service abstractions. First integration test should use a custom, freely distributable homebrew program, not a commercial game.

## Engine layers

1. `ppu_decode` maps an instruction word to a handler. Handlers are the only definition of guest semantics.
2. `ppu_cache.c` groups handlers into blocks. It needs no executable memory and is the baseline on every platform.
3. `ppu_jit.c` compiles a cached block for ARM64. Any instruction without an inline form calls its handler, so a compile request never fails because of an unknown instruction.

A store or host write into a 4 KiB page that holds decoded code bumps the page version. Blocks compare that version on entry, and a block that rewrites its own page ends after the store.

## Why jitCreate returned 0x4759

libounce enables its Jit API in one of two cases: the loader hints the code mapping system calls, or the program links the weak hooks `__nx_jit_map_code` and `__nx_jit_unmap_code`. The kaiHEN environment provides the second path through the `ldr:ro` session that hbloader passes to each NRO, and libkaihen implements the hooks. PS3NX2 did not link it before alpha.15, so jitCreate reported JitUnavailable before attempting any mapping. libkaihen also exposes a persistent writable view, which lets the backend publish a new block without unmapping running code.

## Basic runtime diagnostic

The B button reports the results of a 64-bit little-endian ABI check, a fixed 4 MiB heap sample (one byte every 4 KiB plus the final byte), functional and lock-free 64-bit atomics, a nondecreasing monotonic clock, and a POSIX thread create/join round trip. The heap is freed after each run; the thread is joined before returning. Numeric POSIX error codes are reported if thread creation or join fails.

A passing diagnostic is a baseline only. It is not evidence that RPCS3 can reserve its required address space, that 128-bit atomics are lock-free, that a C++/LLVM build links, or that the GPU backend works. Record actual Switch 2 output before making those decisions. Host tests do not establish native compatibility.
