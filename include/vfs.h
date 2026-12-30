// SPDX-License-Identifier: MIT
#pragma once
#include "ppu.h"
#include <stdio.h>
enum { VFS_FILES=64, VFS_DIRS=8 };
typedef struct {
    FILE *fd[VFS_FILES];
    uint64_t base[VFS_FILES],length[VFS_FILES];
    unsigned image[VFS_FILES];
    const char *disc,*root;
    struct VfsDir *dir[VFS_DIRS];
    int unbounded;
    unsigned opens, bytes;
} Vfs;
PpuStatus vfs_call(Ppu *cpu,Vfs *fs);
PpuStatus vfs_space(Ppu *cpu,Vfs *fs,int block); // free space, or block sizes
void vfs_close(Vfs *fs);
// Reads a whole guest file (up to 64 MiB) into a new host allocation.
int vfs_load(Vfs *fs,const char *path,uint8_t **data,size_t *size);
