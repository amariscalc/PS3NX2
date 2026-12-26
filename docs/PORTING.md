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

## Limits
The interpreter uses a flat allocated byte array, not the real PS3 address-space layout. It implements only addi, addis, ori, lwz, stw, b/bl, add (without overflow/record forms), and exact blr. No CR/XER, SPU, floating point, MMU, general-purpose executable loader, exceptions, or syscalls. LR=0 is a synthetic-test return convention, not a full hardware implementation.

Resolution reduction may reduce GPU workload later, but does not reduce CPU emulation complexity. No performance estimates are claimed.

A limited static ELF importer now accepts only big-endian PPC64 ET_EXEC images with bounded, non-overlapping PT_LOAD segments and a direct executable entry. It does not interpret ABI function descriptors, relocate binaries, or support PS3 SELF files.

## Basic runtime diagnostic

The B button reports the results of a 64-bit little-endian ABI check, a fixed 4 MiB heap sample (one byte every 4 KiB plus the final byte), functional and lock-free 64-bit atomics, a nondecreasing monotonic clock, and a POSIX thread create/join round trip. The heap is freed after each run; the thread is joined before returning. Numeric POSIX error codes are reported if thread creation or join fails.

A passing diagnostic is a baseline only. It is not evidence that RPCS3 can reserve its required address space, that 128-bit atomics are lock-free, that a C++/LLVM build links, or that the GPU backend works. Record actual Switch 2 output before making those decisions. Host tests do not establish native compatibility.
