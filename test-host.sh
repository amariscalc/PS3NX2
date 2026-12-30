#!/usr/bin/env bash
# Host regression. Builds each configuration once, then runs every suite.
#   WITH_RPCS3=1   require the RPCS3 submodule (RawSPU and decoder cross-check)
#   ARM64=0        skip the AArch64 pass (needs a cross compiler and qemu-aarch64)
#   SPU_ORACLE=dir RPCS3 tree with 3rdparty/asmjit, to compare the SPU with RPCS3's interpreter
#   VK_ICD_FILENAMES=json  Vulkan driver for the GPU backend comparison
#   SANITIZE=0     skip the runs under AddressSanitizer, UBSan and ThreadSanitizer
#   ORACLE=0       skip the PowerPC differential (needs a cross compiler and qemu-ppc64)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
upstream=third_party/rpcs3
read -ra core < source/core.list
cflags=(-std=c11 -ffp-contract=off -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -Iinclude)
have_rpcs3=0
if [[ -f "$upstream/rpcs3/Emu/Cell/PPUOpcodes.h" ]]; then have_rpcs3=1
elif [[ "${WITH_RPCS3:-0}" == 1 ]]; then
    echo "Missing RPCS3 submodule; run git submodule update --init third_party/rpcs3" >&2
    exit 1
else echo "SKIP: RPCS3 source not initialized"; fi

# build <directory> <cc> <c++> <rpcs3 0/1> [extra flags]
build() {
    local dir=$1 cc=$2 cxx=$3 full=$4; shift 4
    mkdir -p "$dir"
    local define=(); [[ $full == 1 ]] && define=(-DPS3NX2_RPCS3)
    for unit in "${core[@]}" catalog report library compat platform_probe; do
        "$cc" "${cflags[@]}" "${define[@]}" "$@" -c "source/$unit.c" -o "$dir/$unit.o"
    done
    if [[ $full == 1 ]]; then
        for unit in rpcs3_ppu rpcs3_platform rpcs3_spu; do
            "$cxx" -std=gnu++23 -O2 -Wall -Wextra -Werror -fno-rtti -fno-exceptions -Iinclude \
                -isystem "$upstream" -isystem "$upstream/rpcs3" "$@" -c "source/$unit.cpp" -o "$dir/$unit.o"
        done
        "$cc" "${cflags[@]}" "$@" -c source/rpcs3_platform_tid.c -o "$dir/rpcs3_platform_tid.o"
    fi
}
# program <directory> <cc> <c++> <rpcs3 0/1> <test name> [extra flags]
program() {
    local dir=$1 cc=$2 cxx=$3 full=$4 name=$5; shift 5
    "$cc" "${cflags[@]}" "$@" -Itests -c "tests/$name.c" -o "$dir/$name.main.o"
    local objects=("$dir/$name.main.o")
    for unit in "${core[@]}" catalog report library compat platform_probe; do objects+=("$dir/$unit.o"); done
    if [[ $full == 1 ]]; then
        objects+=("$dir"/{rpcs3_ppu,rpcs3_platform,rpcs3_spu,rpcs3_platform_tid}.o)
        "$cxx" "${objects[@]}" "$@" -lm -o "$dir/$name"
    else "$cc" "${objects[@]}" "$@" -lm -o "$dir/$name"; fi
}
threads_check() { # empty variables would count as zero
    local run=$1 dir=$2; shift 2
    [[ -n $ROUNDS ]] || unset ROUNDS
    [[ -n $LIMIT ]] || unset LIMIT
    ${ROUNDS:+env ROUNDS=$ROUNDS LIMIT=$LIMIT} $run "$dir/test_threads" "$@"
}
# suite <directory> <cc> <c++> <rpcs3 0/1> <runner or ""> [extra flags]
suite() {
    local dir=$1 cc=$2 cxx=$3 full=$4 run=$5; shift 5
    local b=("$dir" "$cc" "$cxx" "$full")
    build "${b[@]}" "$@"
    for name in test_ppu test_platform test_jit test_ppu_jit test_labs test_guest test_core40 test_catalog test_iso test_imports test_display \
                test_triangle test_audio test_sync test_pulse test_mesh test_layout test_runtime \
                test_threads test_half test_audio_sink test_upscale test_library test_shaders; do
        program "${b[@]}" "$name" "$@"
    done
    local g="$dir/guest" ; mkdir -p "$g"
    $run "$dir/test_ppu"
    $run "$dir/test_platform"
    $run "$dir/test_jit"
    $run "$dir/test_ppu_jit"
    python3 tools/demo.py "$g/demo.elf"
    python3 tools/thread_demo.py "$g/THREADS.ELF"
    $run "$dir/test_guest" "$g/demo.elf" "$g/THREADS.ELF"
    python3 tools/memory_demo.py "$g/MEMORY.ELF"
    python3 tools/libc_demo.py "$g/LIBC.ELF"
    $run "$dir/test_core40"
    $run "$dir/test_core40" "$g/MEMORY.ELF"
    $run "$dir/test_core40" "$g/LIBC.ELF"
    if [[ -n "${C_GUEST:-}" ]]; then $run "$dir/test_core40" "$C_GUEST"; fi
    python3 tools/vfs_demo.py "$g/library"
    $run "$dir/test_catalog" "$g/library/"
    python3 tools/iso_fixture.py "$g/library/games/AuroraLab/PS3_GAME" "$g/images/games"
    $run "$dir/test_iso" "$g/images/"
    python3 tools/vfs_demo.py "$g/imports" --imports
    local disc="$g/imports/games/AuroraImports/PS3_GAME"
    $run "$dir/test_imports" "$disc/USRDIR/BOOT.ELF" "$disc"
    python3 tools/display_demo.py "$g/DISPLAY.ELF"
    $run "$dir/test_display" "$g/DISPLAY.ELF"
    python3 tools/display_demo.py "$g/triangle.elf" --triangle
    $run "$dir/test_triangle" "$g/triangle.elf"
    python3 tools/thread_demo.py "$g/sync.elf" --sync
    python3 tools/thread_demo.py "$g/QUEUE.ELF" --queue
    $run "$dir/test_sync" "$g/sync.elf"
    $run "$dir/test_sync" "$g/QUEUE.ELF"
    for layout in stereo pair six eight; do
        python3 tools/audio_demo.py "$g/audio.elf" "$layout"
        $run "$dir/test_audio" "$g/audio.elf"
    done
    python3 -B tools/display_demo.py "$g/PULSE.ELF" --pulse
    python3 tools/wide_demo.py "$g/PULSE.ELF" "$g/WIDE.ELF"
    $run "$dir/test_pulse" "$g/PULSE.ELF"
    $run "$dir/test_pulse" "$g/WIDE.ELF" wide
    $run "$dir/test_layout" "$g/WIDE.ELF"
    python3 -B tools/display_demo.py "$g/mesh.elf" --mesh
    for primitive in strip fan quads; do
        python3 -B tools/display_demo.py "$g/${primitive^^}.ELF" --mesh "--$primitive"
    done
    python3 -B tests/mesh_variants.py "$g"
    $run "$dir/test_mesh" "$g"/{mesh,wide,array,point,badtex,badindex}.elf "$g"/{STRIP,FAN,QUADS}.ELF
    if [[ -x "$tmp/ppc/title.elf" || -f "$tmp/ppc/title.elf" ]]; then $run "$dir/test_runtime" "$tmp/ppc"; fi
    program "${b[@]}" test_settings "$@"
    $run "$dir/test_settings" "$g" "$g/MEMORY.ELF"
    python3 -m json.tool "$g/report.json" >/dev/null
    program "${b[@]}" test_dma "$@"
    python3 tools/spu_demo.py "$g/SPUDMA.ELF"
    python3 tools/spu_demo.py "$g/SPU5.ELF" --multi
    python3 tools/spu_demo.py "$g/SPUVEC.ELF" --vector
    python3 tools/spu_demo.py "$g/SPUKERN.ELF" --multi --kernel
    $run "$dir/test_dma" "$g/SPUDMA.ELF" "$g/SPU5.ELF" "$g/SPUVEC.ELF" "$g/SPUKERN.ELF"
    program "${b[@]}" test_spu_diff "$@"
    program "${b[@]}" test_spu_jit "$@"
    if [[ -f "$tmp/spu-results" ]]; then $run "$dir/test_spu_diff" check "$tmp/spu-results"; fi
    $run "$dir/test_spu_diff"
    $run "$dir/test_spu_jit"
    if compgen -G "$tmp/labs/*.elf" >/dev/null; then
        local labs=("$tmp"/labs/*.elf)
        if [[ -n $run ]]; then for slow in AUDIOSYNC AUDIOVIDEO GPUSTRESS; do labs=("${labs[@]/*$slow.elf/}"); done; fi # real time or long, too slow under QEMU
        $run "$dir/test_labs" ${labs[@]}
        if [[ -f "$tmp/ppc/disc/PS3_GAME/USRDIR/MODULE.PRX" ]]; then # a module in the user's dev_flash takes the place of the host's
            mkdir -p /tmp/ps3nx2-labs/dev_flash/sys/external
            python3 -B tools/fake_module.py "$tmp/ppc/disc/PS3_GAME/USRDIR/MODULE.PRX" /tmp/ps3nx2-labs/dev_flash/sys/external/libl10n.sprx cellL10n UCS2toUTF8
            FIRMWARE=1 $run "$dir/test_labs" "$tmp/labs/MODULES.elf" | tee "$tmp/modules"; grep -q "text from the firmware" "$tmp/modules"
        fi
        # The same programs with workers, RSX thread and audio thread: every frame and every result as in the serial run
        if [[ -z $run ]]; then SPU_WORKERS=3 THREADS=1 "$dir/test_labs" ${labs[@]}; LANES=2 SPU_WORKERS=3 THREADS=1 "$dir/test_labs" ${labs[@]}; fi
        ROUNDS=${run:+1} LIMIT=${run:+12} threads_check "$run" "$dir" "$tmp"/labs/{CELL,SPURS,SPURSJOBS,SHADER,MEMSTRESS}.elf "$g"/{mesh,DISPLAY,QUADS,PULSE}.*
    fi
    $run "$dir/test_half"
    $run "$dir/test_audio_sink"
    $run "$dir/test_upscale"
    $run "$dir/test_library" "$g"
    $run "$dir/test_shaders"
    if [[ $full == 1 ]]; then
        python3 -B tests/check_opcodes.py "$upstream"
        "$cxx" -std=gnu++23 -O2 -Iinclude "$@" tests/test_rpcs3_fields.cpp \
            "$dir"/{rpcs3_ppu,rpcs3_platform,rpcs3_spu,rpcs3_platform_tid,platform,ppu,guest_map,spu,spu_cache,spu_jit,jit_memory}.o -lm -o "$dir/test_rpcs3_fields"
        $run "$dir/test_rpcs3_fields"
    fi
    echo "PASS: suite $(basename "$dir")"
}

# A complete PS3-style program and module, compiled as big-endian PPC64.
ppc=${PPC_CC:-powerpc64-linux-gnu-gcc}
if command -v "$ppc" >/dev/null; then
    PPC_CC=$ppc bash tools/build_title.sh "$tmp/ppc"
    PPC_CC=$ppc bash tools/build_labs.sh "$tmp/labs"
else echo "SKIP: $ppc not installed, compiled guest title not built"; fi
if [[ ${ORACLE:-1} == 1 ]] && command -v "$ppc" >/dev/null && command -v qemu-ppc64 >/dev/null; then
    "$ppc" -O1 -static -maltivec -mcpu=power7 -Itests tests/oracle_ppu.c -o "$tmp/oracle" 2>/dev/null
    "${CC:-cc}" "${cflags[@]}" -Itests tests/test_ppu_diff.c source/{platform,ppu,guest_map}.c -lm -o "$tmp/diff"
    "$tmp/diff" gen "$tmp/cases"
    qemu-ppc64 -cpu power7 "$tmp/oracle" < "$tmp/cases" > "$tmp/results"
    "$tmp/diff" check "$tmp/cases" "$tmp/results"
else echo "SKIP: PowerPC differential (install gcc-powerpc64-linux-gnu and qemu-user)"; fi

asmjit=${SPU_ORACLE:-$upstream}
if [[ $(uname -m) == x86_64 && -f "$asmjit/3rdparty/asmjit/asmjit/src/asmjit/asmjit.h" ]] &&
    bash tools/spu_oracle.sh "$tmp/spu-oracle" "$asmjit"; then "$tmp/spu-oracle" > "$tmp/spu-results"
else echo "SKIP: SPU differential (initialize RPCS3's 3rdparty/asmjit submodule or set SPU_ORACLE)"; fi

suite "$tmp/portable" "${CC:-cc}" "${CXX:-c++}" 0 ""
if [[ $have_rpcs3 == 1 ]]; then suite "$tmp/rpcs3" "${CC:-cc}" "${CXX:-c++}" 1 ""; fi
if [[ ${ARM64:-1} == 1 ]] && command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
    arm=0
    if [[ $have_rpcs3 == 1 ]] && command -v aarch64-linux-gnu-g++ >/dev/null; then arm=1; fi
    suite "$tmp/arm64" aarch64-linux-gnu-gcc aarch64-linux-gnu-g++ "$arm" qemu-aarch64 -static
    if [[ -f "$tmp/cases" && -f "$tmp/results" ]]; then
        aarch64-linux-gnu-gcc "${cflags[@]}" -static -Itests tests/test_ppu_diff.c source/{platform,ppu,guest_map}.c -lm -o "$tmp/diff-arm64"
        qemu-aarch64 "$tmp/diff-arm64" check "$tmp/cases" "$tmp/results"
    fi
else echo "SKIP: AArch64 pass (install gcc/g++-aarch64-linux-gnu and qemu-user)"; fi

# The tool that lists the shaders of the package
if compgen -G "$tmp/labs/*.elf" >/dev/null; then
    mkdir -p "$tmp/shaders"
    "${CC:-cc}" "${cflags[@]}" tools/dump_shaders.c $(sed "s,[^ ]*,$tmp/portable/&.o,g" source/core.list) -lm -o "$tmp/dump-shaders"
    "$tmp/dump-shaders" "$tmp/shaders" 20 "$tmp"/labs/{SHADER,GAMEENGINE,TEXTURELAB}.elf
    compgen -G "$tmp/shaders/*.frag.spv" >/dev/null
fi

# The GPU backend against the reference rasterizer, on any Vulkan 1.3 driver such as lavapipe.
if [[ -f /usr/include/vulkan/vulkan.h ]]; then
    objects=(); for unit in "${core[@]}"; do objects+=("$tmp/portable/$unit.o"); done
    "${CC:-cc}" "${cflags[@]}" tests/test_rsx_gpu.c tests/gpu_vulkan.c "${objects[@]}" -lvulkan -lm -o "$tmp/rsx-gpu"
    "${CC:-cc}" "${cflags[@]}" tests/test_gpu_upscale.c tests/gpu_vulkan.c "${objects[@]}" -lvulkan -lm -o "$tmp/gpu-upscale" && "$tmp/gpu-upscale"
    g="$tmp/portable/guest" rc=0
    if command -v spirv-val >/dev/null; then mkdir -p "$tmp/spirv"; export SPIRV_VAL="$tmp/spirv"; fi
    python3 tools/display_demo.py "$g/triangle.elf" --triangle
    "$tmp/rsx-gpu" "$g"/{triangle,mesh}.elf "$g"/{PULSE,QUADS}.ELF $(compgen -G "$tmp/labs/[AS][RH]*.elf") "$tmp"/labs/TEXTURELAB.elf || rc=$?
    [[ $rc == 0 || $rc == 77 ]] || exit "$rc"
else echo "SKIP: GPU backend comparison (install libvulkan-dev and a Vulkan driver)"; fi

# Sanitizers: damaged input of every format, and the threads of the emulator. Races between threads of a guest
# program on its own memory are part of what is emulated and listed in tests/tsan.supp.
if [[ ${SANITIZE:-1} == 1 ]] && compgen -G "$tmp/labs/*.elf" >/dev/null; then
    checked() { # <directory> <flags> <test>
        mkdir -p "$1"
        local objects=()
        for unit in "${core[@]}" catalog report library compat platform_probe; do "${CC:-cc}" -std=c11 -ffp-contract=off -D_DEFAULT_SOURCE -O1 -g -w -Iinclude $2 -c "source/$unit.c" -o "$1/$unit.o"; objects+=("$1/$unit.o"); done
        "${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -O1 -g -w -Iinclude -Itests $2 "tests/$3.c" "${objects[@]}" -lm -o "$1/$3"
    }
    checked "$tmp/asan" "-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-sanitize=alignment" test_fuzz
    ROUNDS=${FUZZ_ROUNDS:-25} "$tmp/asan/test_fuzz" "$tmp/asan" "$tmp"/labs/{SPURSJOBS,TEXTURELAB,SAVEDATA,CELL}.elf "$tmp/labs/obj/picture.png" tests/guests/picture.jpg $(compgen -G "$tmp/ppc/*.iso" || true)
    "${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/test_trophy.c source/trophy.c -o "$tmp/asan/test_trophy"
    "$tmp/asan/test_trophy" "$tmp/labs/obj/trophy.trp"
    checked "$tmp/tsan" "-fsanitize=thread" test_threads
    ROUNDS=2 LIMIT=4 TSAN_OPTIONS="suppressions=tests/tsan.supp halt_on_error=1" "$tmp/tsan/test_threads" "$tmp"/labs/{CELL,SPURS,SPURSJOBS,SHADER}.elf
else echo "SKIP: sanitizers"; fi

# Host-only pieces: adapters, UI previews and mocked services.
if [[ -f third_party/drako3d/include/drako3d.h ]]; then
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 -Iinclude \
        -Ithird_party/drako3d/include -c source/drako_transfer.c -o "$tmp/drako_transfer.o"
    echo "PASS: Drako3D adapter compiles against pinned API (GPU execution NOT tested)"
else echo "SKIP: Drako3D source not initialized"; fi
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude \
    source/dksh_validate.c tests/test_dksh.c -o "$tmp/test_dksh"
"$tmp/test_dksh"
if [[ -f third_party/uam2/include/uam2rt.h ]]; then
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude \
        -Ithird_party/uam2/include -c source/uam2_shader.c -o "$tmp/uam2_shader.o"
    echo "PASS: UAM2 adapter compiles against pinned API (shader compilation NOT tested)"
else echo "SKIP: UAM2 source not initialized"; fi
python3 -B tests/test_pack.py
"${CC:-cc}" "${cflags[@]}" -DPS3NX2_VERSION='"preview"' -DPS3NX2_DRAKO3D -DPS3NX2_SHADERS \
    source/aurora.c tests/preview_aurora.c $(sed "s,[^ ]*,$tmp/portable/&.o,g" source/core.list) "$tmp"/portable/{catalog,report,library}.o -lm -o "$tmp/preview"
for frame in "1 0" "2.2 0" "2.9 0" "4 0" "4 1" "4 101" "4 72" "4 3" "4 13" "4 23" "4 33" "4 43" "4 53" "4 63" "4 4" "4 5"; do
    "$tmp/preview" $frame "" "$tmp/portable/guest/MEMORY.ELF" > "$tmp/frame"
    test "$(wc -c < "$tmp/frame")" -eq 8294400
done
echo "PASS: Aurora opening, transition, every section and touch mapping"
"${CC:-cc}" "${cflags[@]}" tests/test_texture.c $(sed "s,[^ ]*,source/&.c,g; s,source/guest.c,," source/core.list) -lm -o "$tmp/texture"
"$tmp/texture"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/test_audio_out.c -lm -o "$tmp/audio-out"
"$tmp/audio-out"
echo "PASS: all host suites"
