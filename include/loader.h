// SPDX-License-Identifier: MIT
// Maps PS3 executables and PRX modules and links their imports.
#pragma once
#include "ppu.h"
#include "elf64.h"

enum { VENEER_BASE=0x4ff00000, VENEER_SIZE=0x40000, VENEER_BYTES=32, MODULES=64 };
// Dispatch numbers at and above PRX_TRAP name imports nobody provides.
enum { PRX_TRAP=0x7400, PRX_TRAPS=0x8000-PRX_TRAP };
typedef struct { char module[28]; uint32_t nid; } PrxFunction;
typedef struct { char module[28]; uint32_t nid,address; int variable; unsigned owner; } PrxExport;
typedef struct { char module[28]; uint32_t nid,slot; int variable; unsigned owner; int resolved; } PrxImport;
typedef struct {
    uint32_t id,segment[8],size[8];
    unsigned segments;
    char name[32],path[128];
    uint32_t toc,start,stop;
    enum { MODULE_FREE, MODULE_LOADED, MODULE_STARTED, MODULE_STOPPED } state;
} PrxModule;
typedef struct {
    uint32_t veneers,toc; // toc is published in host function descriptors
    PrxExport *exports;
    PrxImport *imports;
    unsigned export_count,import_count,function_imports,variable_imports,unresolved_variables;
    PrxFunction *traps;
    unsigned trap_count;
    PrxModule modules[MODULES];
    unsigned serial;
} Linker;
typedef struct {
    uint32_t entry_descriptor,entry,toc,image_end;
    uint32_t tls_address,tls_file,tls_size;
    uint32_t sdk,priority,stack_size,malloc_page;
    uint32_t segments,committed;
} ExecImage;

// Error text, or NULL. All ranges are validated before the first page is mapped.
const char *loader_exec(Ppu *mem,const uint8_t *file,size_t size,ExecImage *image,Linker *link);
// Loads a relocatable module at free addresses in [low,high).
const char *loader_prx(Ppu *mem,Linker *link,const uint8_t *file,size_t size,const char *path,
                       uint32_t low,uint32_t high,PrxModule **module);
int loader_unload(Ppu *mem,Linker *link,PrxModule *module);
int loader_link_exports(Ppu *mem,Linker *link,uint32_t start,uint32_t end,unsigned owner,PrxModule *specials);
int loader_link_imports(Ppu *mem,Linker *link,uint32_t start,uint32_t end,unsigned owner);
void loader_release(Linker *link);
// Registry classification of an imported function.
typedef enum { HLE_UNKNOWN, HLE_MISSING, HLE_INCOMPATIBLE, HLE_PARTIAL, HLE_COMPLETE } HleLevel;
HleLevel hle_level(const char *module,uint32_t nid,const char **name);
// Dispatch number for a function PS3NX2 implements, else 0.
unsigned hle_find(const char *module,uint32_t nid);
// The function's name, also when it is not implemented.
const char *hle_name(const char *module,uint32_t nid);
const char *hle_call_name(unsigned call);
