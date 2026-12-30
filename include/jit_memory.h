// SPDX-License-Identifier: MIT
// Executable code buffers with separate writable and executable views.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct {
    uint32_t *rw;
    uint8_t *rx;
    size_t used,size;      // in instructions
    const char *failure;   // failed operation, NULL while healthy
    uint32_t result;       // platform result code of that operation
    void *platform;
} CodeBuffer;
int code_supported(void);                     // this build can execute ARM64 code
void code_create(CodeBuffer *,size_t bytes);  // check failure afterwards
void code_destroy(CodeBuffer *);
int code_writable(CodeBuffer *);              // call before writing through rw
int code_shareable(const CodeBuffer *);    // other threads may execute while code is added
int code_publish(CodeBuffer *,size_t first,size_t count);
