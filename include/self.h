// SPDX-License-Identifier: MIT
// SCE container reader for executables whose segments are stored in the clear:
// development ("fake signed") SELF files, plain or zlib compressed.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef enum { SELF_OK, SELF_NOT_SELF, SELF_ENCRYPTED, SELF_FORMAT, SELF_INFLATE, SELF_MEMORY } SelfStatus;
int self_detect(const uint8_t *file,size_t size);
int self_encrypted(const uint8_t *file,size_t size);
// Rebuilds the inner ELF in a new allocation. Encrypted containers are reported, never processed.
SelfStatus self_extract(const uint8_t *file,size_t size,uint8_t **elf,size_t *elf_size);
const char *self_status(SelfStatus status);
// zlib stream into a caller buffer. Returns the byte count or 0.
size_t self_inflate(const uint8_t *in,size_t size,uint8_t *out,size_t capacity);
