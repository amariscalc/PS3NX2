// SPDX-License-Identifier: MIT
#include "uam2_shader.h"

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int ps3nx2_dksh_compute_layout(const void *image, size_t size) {
    const unsigned char *p = image;
    if (!p || size < 24) return 0;
    const uint32_t magic = le32(p), header = le32(p + 4);
    const uint32_t control = le32(p + 8), code = le32(p + 12);
    const uint32_t programs = le32(p + 16), count = le32(p + 20);
    // Header and program sizes from pinned UAM2 source/dksh.h.
    if (magic != 0x48534b44u || header != 24 || count != 1 ||
        control < 88 || (control & 255) || !code || (code & 255) ||
        control > size || code != size - control ||
        programs < header || programs > control - 64)
        return 0;
    const unsigned char *program = p + programs;
    if (le32(program) != 5) return 0; // Compute stage.
    return le32(program + 4) < code; // Entry within code section.
}
