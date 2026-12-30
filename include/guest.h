// SPDX-License-Identifier: MIT
#ifndef PS3NX2_GUEST_H
#define PS3NX2_GUEST_H
#include "ppu.h"
#include "guest_io.h"
#include "raw_spu.h"
#include "rsx.h"
enum { TRACE=48, MISSING=160 };
typedef struct { char module[28]; uint32_t nid; uint8_t level; } GuestMissing; // level: HleLevel
typedef struct { uint32_t id,thread,lr,arg[3],result; } GuestCall;
typedef struct {
    SpuStats spu,spu_last;
    const char *spu_error;
    uint32_t spu_thread,spu_registers[128][4];
    unsigned trophies;             // unlocked in this run
    unsigned saves,loads,images;   // cellSaveData operations, decoded pictures
    unsigned job_chains,jobs,jobs_finished,job_commands,job_errors; uint64_t job_input; // SPURS jobs, bytes loaded for them
    unsigned spurs_dispatches,spurs_syscalls,spurs_finished; // SPURS tasks
    unsigned spu_groups,spu_threads;
    int audio_thread; double audio_rate; unsigned audio_gaps;  // output device
    unsigned scale_now,scale_changes; double frame_busy_ms; // internal resolution, time of the last frame without waiting
    unsigned ppu_lanes; uint64_t lane_steps[4]; // host threads for guest PPU threads, instructions each ran
    int rsx_thread; uint64_t rsx_busy_us,present_us; // time the RSX thread worked, and inside present
    unsigned spu_workers; // host threads that ran SPUs, 0 when they took turns
    unsigned image_size,arena_size,tls_size;
    unsigned frames, width, height, polls;
    RsxCounters rsx;
    char rsx_error[96];
    uint32_t rsx_words[4];
    const char *graphics;          // backend that drew the frames
    int gpu;
    unsigned media_units,media_pictures; uint64_t media_us;
    unsigned net_calls,rumbles,dialogs,lost_interrupts,audio_underruns,audio_clipped;
    unsigned methods, clears, last_method;
    unsigned triangles,fragments,audio_blocks;
    unsigned vertices,indices,texels,clipped,jit_blocks;
    unsigned workers, switches, joins;
    uint32_t thread_id;
    unsigned opens, bytes, imports, deferred;
    char missing_module[48];
    uint32_t missing_nid,missing_lr;
    const char *jit_backend,*jit_failure;
    uint32_t jit_result;
    unsigned jit_inlined,jit_called,jit_regions,jit_region_blocks;
    uint64_t native_steps;         // PPU instructions executed as translated code
    unsigned spu_blocks,spu_inlined,spu_called;
    uint64_t blocks,block_hits,blocks_retired;
    // Loader
    int container;                 // 1 when the boot file was an unencrypted SELF
    unsigned hle_imports,unresolved_variables,modules;
    uint32_t sdk;
    char module_path[128];
    const char *module_error;
    char system_modules[400]; // what each requested system module came from
    // State at the stop, plus the last service calls
    int cancelled;
    int hung;                      // stopped by the watchdog
    uint64_t started_us,elapsed_us; // host clock runs only
    uint64_t peak_bytes,vram_bytes;
    // Imports that nothing provides, for the dependency report
    unsigned missing_count;
    GuestMissing missing[MISSING];
    const void *gpu_stats;         // GpuStats of the last run, valid until the next
    unsigned threads_alive;
    struct { uint32_t id,pc,lr,blocked; int state,priority; } thread_state[64];
    unsigned spu_groups_running,mfc_queued;
    struct { uint32_t id,pc,op,state,events,mask,reservation,stall,mail,queued; } spu_state[16]; unsigned spus_alive;
    uint32_t lr,ctr,cr;
    uint64_t gpr[32];
    uint64_t calls;
    GuestCall trace[TRACE];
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
