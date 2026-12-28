// SPDX-License-Identifier: MIT
#ifndef PS3NX2_UAM2_SHADER_H
#define PS3NX2_UAM2_SHADER_H
#include <stddef.h>
#include <stdint.h>

// Validate the container layout of a single compute DKSH module.
// This does not certify the underlying GPU instructions.
int ps3nx2_dksh_compute_layout(const void *image, size_t size);
// Compile a fixed, original no-op compute shader; no GPU dispatch.
int ps3nx2_uam2_compute_test(size_t *compiled_size);
#endif
