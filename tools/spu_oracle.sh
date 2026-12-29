#!/usr/bin/env bash
# Builds the RPCS3 SPU interpreter as a stand-alone differential oracle.
#   tools/spu_oracle.sh <output> [rpcs3 source directory]
# Needs an x86-64 host and RPCS3's 3rdparty/asmjit/asmjit submodule (headers only).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out=$1 up=${2:-third_party/rpcs3}
[[ -f "$up/3rdparty/asmjit/asmjit/src/asmjit/asmjit.h" ]] || { echo "Missing asmjit in $up" >&2; exit 2; }
gen=$(mktemp -d); trap 'rm -rf "$gen"' EXIT
cell="$up/rpcs3/Emu/Cell"
# The assembled SHUFB variant needs the JIT runtime; the C++ one is identical in meaning.
python3 - "$cell" "$gen" <<'P'
import re,sys
cell,gen=sys.argv[1:]
s=open(cell+'/SPUInterpreter.cpp').read()
a=s.index('#if defined(ARCH_X64)\nconst spu_intrp_func_t optimized_shufb'); b=s.index('#endif',a)+6
open(gen+'/SPUInterpreter_host.cpp','w').write(s[:a]+s[b:])
# Code generated at startup is not used by these handlers either.
import os
v=open(cell+'/../../util/simd.hpp').read()
os.mkdir(gen+'/util')
v=v.replace('const auto sse41_roundf = build_function_asm<','const auto sse41_roundf = unused_asm<').replace('#pragma once','#pragma once\ntemplate <typename T,typename F> T unused_asm(const char*,F&&) { return nullptr; }',1)
open(gen+'/util/simd.hpp','w').write(v)
t=open(cell+'/SPUThread.cpp').read()
out=''
for n in ('spu_frest_fraction_lut','spu_frest_exponent_lut','spu_frsqest_fraction_lut','spu_frsqest_exponent_lut'):
    m=re.search(r'const u32 '+n+r'\[.*?\};',t,re.S); out+='extern '+m.group(0)+'\n'
open(gen+'/spu_estimates.inc','w').write(out)
out=''
for n in (r'spu_imm_table_t::scale_table_t::scale_table_t\(\)',r'spu_imm_table_t::spu_imm_table_t\(\)'):
    m=re.search(n+r'\n\{.*?\n\}\n',t,re.S); out+=m.group(0)
open(gen+'/spu_imm.inc','w').write(out)
P
g++ -std=gnu++23 -O1 -msse4.1 -mssse3 -w -I"$gen" -I"$cell" -Itests -I"$up" -I"$up/rpcs3" -I"$up/3rdparty" -I"$up/3rdparty/asmjit/asmjit" \
    -I"$up/3rdparty/asmjit/asmjit/src" -DASMJIT_STATIC -c tests/oracle_spu.cpp -o "$gen/oracle.o"
# Handlers under test never reach the emulator services, so those stay undefined.
cat > "$gen/stub.cpp" <<'P'
#include <cstdlib>
#include <cstddef>
namespace logs { struct channel; struct registerer { registerer(channel&); }; registerer::registerer(channel&) {} }
namespace utils { unsigned long long _get_main_tid() { return 0; } bool has_avx() { return false; } }
P
g++ -no-pie "$gen/oracle.o" "$gen/stub.cpp" -Wl,--unresolved-symbols=ignore-all -o "$out"
