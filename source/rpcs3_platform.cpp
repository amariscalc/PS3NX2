// SPDX-License-Identifier: MIT
// Minimal platform symbols required by RPCS3's opcode lookup table.
// This is NOT a replacement for the complete RPCS3 platform layer.
#include "util/types.hpp"
#include <cstdio>
#include <cstdlib>

extern "C" uint64_t ps3nx2_main_tid(void);

namespace utils {
u64 _get_main_tid() { return ps3nx2_main_tid(); }
}

namespace fmt {
[[noreturn]] void raw_range_error(std::source_location loc, usz index, usz count) {
    std::fprintf(stderr, "RPCS3 range error at %s:%u (index %zu, size %zu)\n",
                 loc.file_name(), static_cast<unsigned>(loc.line()),
                 static_cast<size_t>(index), static_cast<size_t>(count));
    std::abort();
}
}
