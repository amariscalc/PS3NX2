// SPDX-License-Identifier: MIT
#ifndef PS3NX2_DRAKO_TRANSFER_H
#define PS3NX2_DRAKO_TRANSFER_H
#include <stddef.h>
#include <stdint.h>

// Initial synchronous GPU transfer primitive; accepts only ordinary buffers.
// Returns zero if the transfer fails, with no writes to output before success.
int drako_transfer_words(const uint32_t *input, uint32_t *output, size_t count);
int ps3_present(void);
int drako_transfer_selftest(void);
#endif
