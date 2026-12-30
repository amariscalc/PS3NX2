# Runtime shader compilation

PS3NX2 uses the pinned [UAM2](https://github.com/ouncebrew/uam2) revision
52555241e19093ba013bf54f9392ac90f6be7849. The optional adapter compiles a
fixed original SPIR-V compute module to DKSH through the official
`uam2rt_compile_spirv` API. It releases the compiler output and log using
`free`, balances init/exit, and checks container layout. This is not
RSX shader translation, which docs/RSX.md describes.

## Building the dependency

Initialize the UAM2 submodule and its dependencies. Use the same
ounce-devkit environment as the NRO. Follow the pinned UAM2 README for
its Meson/Ninja, Rust and Mesa build prerequisites. The pinned cross file
expects devkitPro under `/opt/devkitpro`.

```bash
git submodule update --init --recursive third_party/uam2
cd third_party/uam2
rustup toolchain install 1.98.1 --component rust-src
export RUSTUP_TOOLCHAIN=1.98.1
./cross/rust/build-std-sysroot.sh
meson setup build-switch2 --cross-file cross/switch2.cross -Druntime=true
ninja -C build-switch2
cd ../..
```

The Makefile looks for the generated
`third_party/uam2/build-switch2/source/libuam2rt.a` first, then for an
installed archive in `$DEVKITPRO/portlibs/switch2/lib`. An absolute
`UAM2_ARCHIVE=/path/to/libuam2rt.a` can override this. Make sure a library
from the pinned revision and target is used. If building in Docker,
preserve the local build output in the mounted repository so the next
container can access it.

```bash
bash switch2.sh WITH_DRAKO3D=1 WITH_UAM2=1 2>&1 | tee build-uam2.log
```

Press L to compile the synthetic shader. A successful response reports
the returned DKSH byte count. This is deliberately separate from the
Drako3D transfer test (Y).

## Tests and limitations

`source/shader_store.c` calls the compiler from a background thread. `tests/test_shaders.c`
checks queueing, storage, per-title lists and packs with a compiler that is part of the test.
Every shader module of the bundled programs and of the PSL1GHT samples has been compiled to DKSH with
the pinned compiler on a PC, about 13 ms each, and the package carries them. The emulator has been linked for
Switch 2 with `libuam2rt.a` built from this revision. **Neither the compiler on the console nor the resulting
shaders have run on hardware.** No PS3 firmware or commercial shader assets are included.
