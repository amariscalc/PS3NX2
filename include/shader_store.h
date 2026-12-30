// SPDX-License-Identifier: MIT
// Compiled shaders: a background compiler thread, a persistent directory and packs that move between consoles.
#ifndef PS3NX2_SHADER_STORE_H
#define PS3NX2_SHADER_STORE_H
#include <stddef.h>
#include <stdint.h>
typedef struct ShaderStore ShaderStore;
// Returns the binary (malloc) or NULL. Runs on the store's thread, one call at a time. NULL compiler: only stored shaders exist.
typedef void *(*ShaderCompiler)(void *user,const uint32_t *spirv,size_t words,int fragment,size_t *size,char **log);
typedef struct { uint32_t compiled,failed,loaded,pending,preloaded; uint64_t compile_us; char error[96]; } ShaderStats;
// directory: holds <key>.dksh. title: names the list of shaders that are loaded ahead, may be NULL. Without wait the caller never blocks.
ShaderStore *shader_store_open(const char *directory,const char *title,ShaderCompiler,void *user,int wait);
void shader_store_close(ShaderStore *);
// 1: *data holds the binary, owned by the caller. 0: still compiling. -1: cannot be compiled.
int shader_store_get(ShaderStore *,uint64_t key,const uint32_t *spirv,size_t words,int fragment,uint8_t **data,size_t *size);
void shader_store_stats(ShaderStore *,ShaderStats *);
int shader_store_idle(ShaderStore *);
// One file with every shader of a directory, checked when it is read. Return the number of shaders, or -1.
int shader_pack_export(const char *directory,const char *file);
int shader_pack_import(const char *file,const char *directory);
#endif
