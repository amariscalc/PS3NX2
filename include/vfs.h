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
// Reads or writes at a place of an open file without moving its position. Returns an LV2 error, or 1 for a bad address.
uint32_t vfs_at(Ppu *cpu,Vfs *fs,uint64_t fd,uint64_t offset,uint64_t buffer,uint64_t size,int write,uint64_t *done);
void vfs_close(Vfs *fs);
// Host access to writable mounts, by guest path
typedef struct { char name[64]; uint64_t size; int64_t time; int directory; } VfsItem;
FILE *vfs_host_open(Vfs *,const char *guest,const char *mode);
int vfs_host_folder(Vfs *,const char *guest);
int vfs_host_list(Vfs *,const char *guest,VfsItem *,int most,int64_t times[3]); // number of entries, -1 when there is no such folder
int vfs_host_remove(Vfs *,const char *folder,const char *name);
uint64_t vfs_host_free(Vfs *);
// Reads a whole guest file (up to 64 MiB) into a new host allocation.
int vfs_load(Vfs *fs,const char *path,uint8_t **data,size_t *size);
