// SPDX-License-Identifier: MIT
#ifndef PS3NX2_GUEST_H
#define PS3NX2_GUEST_H
#include "ppu.h"
#include "guest_io.h"
#include "raw_spu.h"
typedef struct {
    SpuStats spu;
    unsigned image_size,arena_size,tls_size;
    unsigned frames, width, height, polls;
    unsigned methods, clears, last_method;
    unsigned triangles,fragments,audio_blocks,jit_steps;
    unsigned vertices,indices,texels,clipped,jit_blocks;
    unsigned workers, switches, joins;
    uint32_t thread_id;
    unsigned opens, bytes, imports, deferred;
    char missing_module[48];
    uint32_t missing_nid,missing_lr;
    const char *jit_backend,*jit_failure;
    uint32_t jit_result,jit_pc;
    unsigned jit_candidates,decoded_steps,decoded_hits,decoded_transfers,decoded_branches;
    char module[48];
    uint32_t nid;
    uint32_t entry, toc, pc, opcode, exit_code;
    uint64_t steps, syscall_id;
    PpuStatus status;
    int exited;
    size_t length;
    char tty[2049];
} GuestReport;
const char *guest_run_io(const char *,const char *,GuestReport *,const GuestIO *);
// Returns NULL once execution started. Inspect status and exited for the outcome.
const char *guest_run_file(const char *path, GuestReport *out);
const char *guest_run_disc(const char *path,const char *disc,GuestReport *out);
#endif
