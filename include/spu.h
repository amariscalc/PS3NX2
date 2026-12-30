// SPDX-License-Identifier: MIT
// Synergistic Processor Unit: 128 registers, 256 KiB local store, channels and MFC.
// Quadwords are four host-order words, word 0 being the preferred slot.
#pragma once
#include "ppu.h"
enum { SPU_LS=0x40000, SPU_MASK=0x3fffc, MFC_QUEUE=16, SPU_GRANULE=10 };
typedef enum {
    SPU_OK, SPU_INVALID, SPU_UNKNOWN, SPU_LIMIT, SPU_STALL, SPU_HALTED,
    SPU_REDECODE // internal: a store retired predecoded code
} SpuStatus;
enum { SPU_IDLE, SPU_RUNNING, SPU_STOPPED, SPU_HALT };
typedef struct {
    uint64_t steps,native_steps;
    uint32_t get_bytes,put_bytes,received,sent,pc,opcode;
    uint32_t dma_commands,dma_lists,atomics,atomic_failures,signals,stalls,max_queue;
    uint64_t limit; // zero keeps the one million step test limit
} SpuStats;
typedef struct { uint32_t cmd,lsa,size,tag; uint64_t ea; } MfcCommand;
typedef struct Spu Spu;
typedef struct SpuCache SpuCache;
struct SpuJit;
typedef struct {
    // stop with code: OK continues after the instruction, STALL retries it later.
    SpuStatus (*stop)(Spu *,uint32_t code);
    // Managed SPU outbound interrupt mailbox (events and event flags).
    SpuStatus (*interrupt)(Spu *,uint32_t value);
    // Effective addresses of other SPUs: local store and signal registers. 0 none there, 1 done, -1 busy.
    int (*remote)(Spu *,uint64_t ea,uint32_t size,uint32_t lsa,int put);
    uint64_t (*timebase)(Spu *);
} SpuHooks;
struct Spu {
    uint32_t r[128][4] __attribute__((aligned(16)));
    uint32_t pc,state,stop;
    uint32_t lsa,eah,eal,size,tag,tag_mask;
    uint32_t *ls;
    uint8_t code[SPU_LS>>SPU_GRANULE];     // granules holding decoded code
    uint32_t version[SPU_LS>>SPU_GRANULE];
    // Mailboxes and signals
    uint32_t in[4],in_count,out,out_full,intr,intr_full;
    uint32_t signal[2],signal_full[2],signal_or;
    // MFC
    uint32_t tag_update,tag_ready;
    uint32_t atomic,atomic_full,list_stall,list_ack;
    MfcCommand queue[MFC_QUEUE],proxy;
    uint32_t proxy_mask;
    unsigned queued;
    uint64_t reservation;
    int reserved;
    uint8_t line[128];
    uint32_t line_version;                 // of the reserved line, see host_lock.h
    // Events and decrementer
    uint32_t event_mask,event_ack_lr,event_tm,dec_value,dec_armed;
    uint64_t dec_start;
    uint32_t interrupts,srr0,fpscr[4];
    int stalled; // waiting on a channel
    Ppu memory;  // address translation only
    SpuStats *stats;
    const SpuHooks *hooks;
    void *user;
    unsigned index;
    SpuCache *cache;
    // Execution on worker threads
    uint32_t lock[3];                      // HostLock
    int shared;                            // other threads run at the same time
    uint32_t deferred;                     // waits for the emulation thread
    uint32_t lane,fault,passes;            // worker running it, its error, slices without progress
    uint32_t *full;                        // set when the shared code buffer has to be reset
    SpuStats own;
};
typedef SpuStatus (*SpuFn)(Spu *,uint32_t);
void spu_prepare(void);                 // fills the decoder before threads start
SpuFn spu_decode(uint32_t word,int *control);
Spu *spu_create(uint8_t *ram,size_t size,GuestMap *map,SpuStats *stats);
void spu_destroy(Spu *);
// Runs up to budget instructions. OK covers "budget used", "stopped" and "stalled".
SpuStatus spu_run(Spu *,unsigned budget);
SpuStatus spu_step(Spu *);
void spu_drain(Spu *);
SpuStatus spu_single(Spu *);                    // one step inside the caller's float mode
void spu_deliver(Spu *);                        // takes a pending interrupt
SpuStatus spu_proxy(Spu *,const MfcCommand *); // PPU side MFC command, executed at once
int spu_mail(Spu *,uint32_t value);            // 0 when the inbound mailbox is full
void spu_signal(Spu *,unsigned which,uint32_t value);
uint32_t spu_events(Spu *);
uint64_t spu_wake_time(Spu *);                 // decrementer expiry in timebase ticks, or UINT64_MAX
void spu_touch(Spu *,uint32_t lsa,uint32_t size);
void spu_ls_read(const Spu *,uint32_t lsa,uint8_t *out,uint32_t size);
void spu_ls_write(Spu *,uint32_t lsa,const uint8_t *in,uint32_t size);
int spu_selftest(void);
// Block cache and ARM64 backend
SpuCache *spu_cache_create(struct SpuJit *); // NULL keeps the interpreter
void spu_cache_destroy(SpuCache *);
SpuStatus spu_cache_run(SpuCache *,Spu *,unsigned budget);
