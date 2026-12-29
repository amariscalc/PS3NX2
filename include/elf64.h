// SPDX-License-Identifier: MIT
#ifndef PS3NX2_ELF64_H
#define PS3NX2_ELF64_H
#include <stddef.h>
#include <stdint.h>

enum { ELF_IMAGE_MIN=31*1024*1024, ELF_IMAGE_LIMIT=320*1024*1024 };
typedef struct {
    uint32_t image_size,tls_offset,tls_file,tls_size;
} ElfLayout;

typedef enum {
    ELF64_OK, ELF64_FORMAT, ELF64_RANGE, ELF64_UNSUPPORTED
} Elf64Status;

Elf64Status elf64_layout(const uint8_t *file,size_t size,ElfLayout *layout);

// Import a static, big-endian PPC64 ELF into caller-owned guest RAM.
// No relocations, SELF, firmware, dynamic linker or execution on the host.
// file and memory must be disjoint; on failure memory and entry are unchanged.
Elf64Status elf64_load_ppc(const uint8_t *file, size_t file_size,
                          uint8_t *memory, size_t memory_size,
                          uint32_t *entry);
Elf64Status elf64_load_guest(const uint8_t *file, size_t file_size,
                             uint8_t *ram, size_t size, uint32_t *entry, uint32_t *toc);
int elf64_imports(const uint8_t *,size_t,const uint8_t *,size_t,unsigned *,char [48],uint32_t *);
// Pass the mapped image capacity plus a reserved 4096-byte page.
enum { PRX_TRAP=0x7100, PRX_MAX=128 };
typedef struct { char module[48]; uint32_t nid; } PrxFunction;
typedef struct { unsigned count; PrxFunction functions[PRX_MAX]; } PrxDeferred;
int elf64_link_guest(const uint8_t *,size_t,uint8_t *,size_t,uint32_t,PrxDeferred *);
int elf64_link_fs(const uint8_t *,size_t,uint8_t *,size_t,uint32_t);
int elf64_selftest(void);
#endif
