#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -Iinclude source/ppu.c source/elf64.c tests/test_ppu.c -o "$tmp/test_ppu"
"$tmp/test_ppu"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -pthread -Iinclude source/platform_probe.c tests/test_platform.c -o "$tmp/test_platform"
"$tmp/test_platform"

python3 tools/demo.py "$tmp/demo.elf"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude source/ppu.c source/elf64.c source/guest.c source/vfs.c tests/test_guest.c -o "$tmp/guest"
python3 tools/thread_demo.py "$tmp/THREADS.ELF"
"$tmp/guest" "$tmp/demo.elf" "$tmp/THREADS.ELF"

# The upstream-backed mode is required when WITH_RPCS3=1.
upstream=third_party/rpcs3
if [[ -f "$upstream/rpcs3/Emu/Cell/PPUOpcodes.h" ]]; then
    "${CXX:-c++}" -std=gnu++23 -Wall -Wextra -Werror -O2 -fno-rtti -fno-exceptions \
        -Iinclude -isystem "$upstream" -isystem "$upstream/rpcs3" \
        -c source/rpcs3_ppu.cpp -o "$tmp/rpcs3_ppu.o"
    "${CXX:-c++}" -std=gnu++23 -Wall -Wextra -Werror -O2 -fno-rtti -fno-exceptions \
        -isystem "$upstream" -isystem "$upstream/rpcs3" \
        -c source/rpcs3_platform.cpp -o "$tmp/rpcs3_platform.o"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 \
        -c source/rpcs3_platform_tid.c -o "$tmp/rpcs3_platform_tid.o"
    "${CXX:-c++}" -std=gnu++23 -Wall -Wextra -Werror -O2 -Iinclude \
        -isystem "$upstream" -isystem "$upstream/rpcs3" -fno-rtti -fno-exceptions -c source/rpcs3_spu.cpp -o "$tmp/spu.o"
    "${CXX:-c++}" -std=gnu++23 -O2 -Iinclude "$tmp/spu.o" tests/test_rpcs3_fields.cpp "$tmp/rpcs3_ppu.o" "$tmp/rpcs3_platform.o" "$tmp/rpcs3_platform_tid.o" -o "$tmp/test_rpcs3_fields"
    "$tmp/test_rpcs3_fields"
    for src in source/ppu.c source/elf64.c tests/test_ppu.c; do
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -DPS3NX2_RPCS3 \
            -Iinclude -c "$src" -o "$tmp/$(basename "$src" .c).o"
    done
    "${CXX:-c++}" "$tmp/ppu.o" "$tmp/elf64.o" "$tmp/test_ppu.o" \
        "$tmp/rpcs3_ppu.o" "$tmp/rpcs3_platform.o" "$tmp/rpcs3_platform_tid.o" -o "$tmp/test_rpcs3_ppu"
    "$tmp/test_rpcs3_ppu"
    python3 tools/demo.py "$tmp/demo-rpcs3.elf"
    for src in source/guest.c source/vfs.c tests/test_guest.c; do
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -DPS3NX2_RPCS3 \
            -Iinclude -c "$src" -o "$tmp/$(basename "$src" .c).o"
    done
    "${CXX:-c++}" "$tmp/ppu.o" "$tmp/elf64.o" "$tmp/guest.o" "$tmp/vfs.o" "$tmp/spu.o" "$tmp/test_guest.o" \
        "$tmp/rpcs3_ppu.o" "$tmp/rpcs3_platform.o" "$tmp/rpcs3_platform_tid.o" -o "$tmp/guest-rpcs3"
    python3 tools/thread_demo.py "$tmp/THREADS.ELF"
    "$tmp/guest-rpcs3" "$tmp/demo-rpcs3.elf" "$tmp/THREADS.ELF"
    python3 tools/spu_demo.py "$tmp/SPUDMA.ELF"
    python3 tools/spu_demo.py "$tmp/SPU5.ELF" --multi
    python3 tools/spu_demo.py "$tmp/SPUVEC.ELF" --vector
    python3 tools/spu_demo.py "$tmp/SPUKERN.ELF" --multi --kernel
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c tests/test_dma.c -o "$tmp/dma.o"
    "${CXX:-c++}" "$tmp/ppu.o" "$tmp/elf64.o" "$tmp/guest.o" "$tmp/vfs.o" "$tmp/spu.o" "$tmp/dma.o" \
        "$tmp/rpcs3_ppu.o" "$tmp/rpcs3_platform.o" "$tmp/rpcs3_platform_tid.o" -o "$tmp/dma"
    "$tmp/dma" "$tmp/SPUDMA.ELF" "$tmp/SPU5.ELF" "$tmp/SPUVEC.ELF" "$tmp/SPUKERN.ELF"
    echo "PASS: PPU and ELF regression suite with RPCS3 bitfields and dispatch"
elif [[ "${WITH_RPCS3:-0}" == 1 ]]; then
    echo "Missing RPCS3 submodule; run git submodule update --init third_party/rpcs3" >&2
    exit 1
else
    echo "SKIP: RPCS3 source not initialized"
fi
if [[ -f third_party/drako3d/include/drako3d.h ]]; then
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 -Iinclude \
        -Ithird_party/drako3d/include -c source/drako_transfer.c -o "$tmp/drako_transfer.o"
    echo "PASS: Drako3D adapter compiles against pinned API (GPU execution NOT tested)"
else
    echo "SKIP: Drako3D source not initialized"
fi

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude \
    source/dksh_validate.c tests/test_dksh.c -o "$tmp/test_dksh"
"$tmp/test_dksh"
if [[ -f third_party/uam2/include/uam2rt.h ]]; then
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude \
        -Ithird_party/uam2/include -c source/uam2_shader.c -o "$tmp/uam2_shader.o"
    echo "PASS: UAM2 adapter compiles against pinned API (shader compilation NOT tested)"
else
    echo "SKIP: UAM2 source not initialized"
fi
python3 -B tests/test_pack.py

python3 tools/memory_demo.py "$tmp/MEMORY.ELF"
python3 tools/libc_demo.py "$tmp/LIBC.ELF"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude source/ppu.c source/elf64.c source/guest.c source/vfs.c tests/test_core40.c -o "$tmp/core40"
"$tmp/core40"
"$tmp/core40" "$tmp/MEMORY.ELF"
"$tmp/core40" "$tmp/LIBC.ELF"
if [[ -x "$tmp/guest-rpcs3" ]]; then
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c tests/test_core40.c -o "$tmp/core40.o"
    "${CXX:-c++}" "$tmp/ppu.o" "$tmp/elf64.o" "$tmp/guest.o" "$tmp/vfs.o" "$tmp/spu.o" "$tmp/core40.o" \
        "$tmp/rpcs3_ppu.o" "$tmp/rpcs3_platform.o" "$tmp/rpcs3_platform_tid.o" -o "$tmp/core-rpcs3"
    "$tmp/core-rpcs3"
    "$tmp/core-rpcs3" "$tmp/MEMORY.ELF"
    "$tmp/core-rpcs3" "$tmp/LIBC.ELF"
    if [[ -n "${C_GUEST:-}" ]]; then "$tmp/core-rpcs3" "$C_GUEST"; fi
fi

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -DPS3NX2_VERSION='"preview"' \
    -DPS3NX2_DRAKO3D -DPS3NX2_SHADERS source/aurora.c source/catalog.c tests/preview_aurora.c -lm -o "$tmp/preview"
for frame in "1 0" "2.2 0" "2.9 0" "4 0" "4 1" "4 2"; do
    "$tmp/preview" $frame > "$tmp/frame"
    test "$(wc -c < "$tmp/frame")" -eq 8294400
done
echo "PASS: Aurora opening, transition and all three views"

python3 tools/vfs_demo.py "$tmp/library"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c source/catalog.c -o "$tmp/catalog.o"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c tests/test_catalog.c -o "$tmp/check_library.o"
if [[ -x "$tmp/guest-rpcs3" ]]; then
    "${CXX:-c++}" "$tmp/ppu.o" "$tmp/elf64.o" "$tmp/guest.o" "$tmp/vfs.o" "$tmp/spu.o" \
        "$tmp/rpcs3_ppu.o" "$tmp/rpcs3_platform.o" "$tmp/rpcs3_platform_tid.o" \
        "$tmp/catalog.o" "$tmp/check_library.o" -lm -o "$tmp/check_library"
else
    "${CC:-cc}" -std=c11 -O2 -Iinclude source/{ppu,guest,vfs,elf64}.c "$tmp/catalog.o" "$tmp/check_library.o" -lm -o "$tmp/check_library"
fi
"$tmp/check_library" "$tmp/library/"
python3 tools/iso_fixture.py "$tmp/library/games/AuroraLab/PS3_GAME" "$tmp/images/games"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c tests/test_iso.c -o "$tmp/iso.o"
if [[ -x "$tmp/guest-rpcs3" ]]; then
    "${CXX:-c++}" "$tmp"/{ppu,elf64,guest,vfs,spu,iso,catalog,rpcs3_ppu,rpcs3_platform,rpcs3_platform_tid}.o -lm -o "$tmp/iso"
else
    "${CC:-cc}" -std=c11 -O2 -Iinclude source/{ppu,guest,vfs,elf64}.c "$tmp/iso.o" "$tmp/catalog.o" -lm -o "$tmp/iso"
fi
"$tmp/iso" "$tmp/images/"

python3 tools/vfs_demo.py "$tmp/imports" --imports
disc="$tmp/imports/games/AuroraImports/PS3_GAME"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude source/{ppu,guest,vfs,elf64}.c tests/test_imports.c -o "$tmp/import-test"
"$tmp/import-test" "$disc/USRDIR/BOOT.ELF" "$disc"
if [[ -x "$tmp/guest-rpcs3" ]]; then
    python3 tools/vfs_demo.py "$tmp/imports" --imports
    "${CC:-cc}" -std=c11 -Iinclude -c tests/test_imports.c -o "$tmp/import.o"
    "${CXX:-c++}" "$tmp"/{ppu,elf64,guest,vfs,spu,import,rpcs3_ppu,rpcs3_platform,rpcs3_platform_tid}.o -o "$tmp/import-rpcs3"
    "$tmp/import-rpcs3" "$disc/USRDIR/BOOT.ELF" "$disc"
fi

python3 tools/display_demo.py "$tmp/DISPLAY.ELF"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c tests/test_display.c -o "$tmp/display.o"
"${CC:-cc}" -std=c11 -O2 -Iinclude source/{ppu,guest,vfs,elf64}.c "$tmp/display.o" -o "$tmp/display"
"$tmp/display" "$tmp/DISPLAY.ELF"
if [[ -x "$tmp/guest-rpcs3" ]]; then
    "${CXX:-c++}" "$tmp"/{ppu,elf64,guest,vfs,spu,display,rpcs3_ppu,rpcs3_platform,rpcs3_platform_tid}.o -o "$tmp/display-rpcs3"
    python3 tools/display_demo.py "$tmp/DISPLAY.ELF"
    "$tmp/display-rpcs3" "$tmp/DISPLAY.ELF"
fi

# Exercise the additional guest paths with both decoders.
for mode in portable rpc; do
    if [[ $mode == rpc && ! -x "$tmp/guest-rpcs3" ]]; then continue; fi
    python3 tools/display_demo.py "$tmp/triangle.elf" --triangle
    python3 tools/thread_demo.py "$tmp/sync.elf" --sync
    python3 tools/thread_demo.py "$tmp/QUEUE.ELF" --queue
    python3 -B tools/display_demo.py "$tmp/PULSE.ELF" --pulse
    python3 tools/wide_demo.py "$tmp/PULSE.ELF" "$tmp/WIDE.ELF"
    python3 -B tools/display_demo.py "$tmp/mesh.elf" --mesh
    for primitive in strip fan quads; do
        python3 -B tools/display_demo.py "$tmp/${primitive^^}.ELF" --mesh "--$primitive"
    done
    python3 -B tests/mesh_variants.py "$tmp"
    echo "Guest decoder: $mode"
    for name in triangle audio sync pulse mesh; do
        "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude -c "tests/test_$name.c" -o "$tmp/probe.o"
        if [[ $mode == rpc ]]; then
            "${CXX:-c++}" "$tmp"/{ppu,elf64,guest,vfs,spu,probe,rpcs3_ppu,rpcs3_platform,rpcs3_platform_tid}.o -o "$tmp/probe"
        else
            "${CC:-cc}" -std=c11 -O2 -Iinclude source/{ppu,guest,vfs,elf64}.c "$tmp/probe.o" -o "$tmp/probe"
        fi
        if [[ $name == mesh ]]; then
            "$tmp/probe" "$tmp"/{mesh,wide,array,point,badtex,badindex}.elf "$tmp"/{STRIP,FAN,QUADS}.ELF
        elif [[ $name == pulse ]]; then
            "$tmp/probe" "$tmp/PULSE.ELF"
            "$tmp/probe" "$tmp/WIDE.ELF" wide
        elif [[ $name == sync ]]; then
            "$tmp/probe" "$tmp/sync.elf"
            "$tmp/probe" "$tmp/QUEUE.ELF"
        elif [[ $name == audio ]]; then
            for layout in stereo pair six eight; do
                python3 tools/audio_demo.py "$tmp/audio.elf" "$layout"
                "$tmp/probe" "$tmp/audio.elf"
            done
        else
            "$tmp/probe" "$tmp/$name.elf"
        fi
    done
done
if [[ $(uname -sm) == 'Linux x86_64' ]]; then
    python3 tools/display_demo.py "$tmp/triangle.elf" --triangle
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -D_GNU_SOURCE -DPS3NX2_TEST_JIT -Iinclude \
        source/{ppu,guest,vfs,elf64}.c tests/test_triangle.c -o "$tmp/jit"
    "$tmp/jit" "$tmp/triangle.elf"
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -D_GNU_SOURCE -DPS3NX2_TEST_JIT -Iinclude \
        source/{ppu,guest,vfs,elf64}.c tests/test_pulse.c -o "$tmp/jit-pulse"
    "$tmp/jit-pulse" "$tmp/PULSE.ELF"
    "$tmp/jit-pulse" "$tmp/WIDE.ELF" wide
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -D_GNU_SOURCE -DPS3NX2_TEST_JIT -Iinclude source/ppu.c tests/test_jit.c -o "$tmp/parity"
    "$tmp/parity"
    fallback=(-std=c11 -O2 -Wall -Wextra -Werror -D_GNU_SOURCE -DPS3NX2_TEST_JIT -DPS3NX2_SIMULATE_JIT_FAILURE -Iinclude)
    "${CC:-cc}" "${fallback[@]}" source/ppu.c tests/test_jit.c -o "$tmp/decoded"
    "$tmp/decoded"
    "${CC:-cc}" "${fallback[@]}" source/{ppu,guest,vfs,elf64}.c tests/test_pulse.c -o "$tmp/decoded-wide"
    "$tmp/decoded-wide" "$tmp/WIDE.ELF" wide
    echo "PASS: decoded ALU fallback after simulated JIT failure"
    echo "PASS: native x86-64 PPU block executed in triangle guest"
fi
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/test_texture.c source/{ppu,vfs,elf64}.c -o "$tmp/texture"
"$tmp/texture"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror tests/test_audio_out.c -o "$tmp/audio-out"
"$tmp/audio-out"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/test_layout.c source/{elf64,ppu}.c -o "$tmp/layout"
"$tmp/layout" "$tmp/WIDE.ELF"
