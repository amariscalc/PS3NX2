// SPDX-License-Identifier: MIT
#pragma once
#include "ppu.h"
#include <stdio.h>
typedef struct {
    FILE *fd[8];
    const char *disc;
    unsigned opens, bytes;
} Vfs;
PpuStatus vfs_call(Ppu *cpu,Vfs *fs);
void vfs_close(Vfs *fs);
