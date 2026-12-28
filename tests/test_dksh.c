// SPDX-License-Identifier: MIT
#include "uam2_shader.h"
#include <assert.h>
#include <stdio.h>

static void put32(unsigned char *p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i));
}

int main(void) {
    unsigned char fixture[512] = {0};
    put32(fixture, 0x48534b44u);
    put32(fixture + 4, 24);
    put32(fixture + 8, 256);
    put32(fixture + 12, 256);
    put32(fixture + 16, 24);
    put32(fixture + 20, 1);
    put32(fixture + 24, 5);
    // Layout-only fixture: it is intentionally NOT executable shader code.
    assert(ps3nx2_dksh_compute_layout(fixture, sizeof fixture));
    assert(!ps3nx2_dksh_compute_layout(NULL, sizeof fixture));
    for (size_t i = 0; i < sizeof fixture; ++i)
        assert(!ps3nx2_dksh_compute_layout(fixture, i));
    put32(fixture + 12, UINT32_MAX);
    assert(!ps3nx2_dksh_compute_layout(fixture, sizeof fixture));
    put32(fixture + 12, 256);
    put32(fixture + 16, 255);
    assert(!ps3nx2_dksh_compute_layout(fixture, sizeof fixture));
    put32(fixture + 16, 24);
    put32(fixture + 24, 0);
    assert(!ps3nx2_dksh_compute_layout(fixture, sizeof fixture));
    put32(fixture + 24, 5);
    put32(fixture + 28, 256);
    assert(!ps3nx2_dksh_compute_layout(fixture, sizeof fixture));
    puts("PASS: bounded DKSH compute container layout checks");
}
