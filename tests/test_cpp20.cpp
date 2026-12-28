// SPDX-License-Identifier: MIT
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <span>
#include <cstdio>

int main() {
    static_assert(sizeof(void*) == 8);
    static_assert(std::endian::native == std::endian::little);
    std::array<std::uint32_t, 2> data{40, 2};
    std::span<const std::uint32_t> view(data);
    std::atomic<std::uint64_t> counter{view[0]};
    counter.fetch_add(view[1], std::memory_order_relaxed);
    if (counter.load() != 42 || std::rotl(std::uint32_t{1}, 8) != 256)
        return 1;
    std::puts("PASS: C++20 ABI, span, bit operations and atomic64");
    return 0;
}
