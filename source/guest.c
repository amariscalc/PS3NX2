// SPDX-License-Identifier: MIT
#include "guest.h"
#include "elf64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RAM = 32*1024*1024, STACK = 1024*1024, MAX_FILE = 16*1024*1024 };

enum { PAGE=65536, PAGES=256, HEAP=PAGE*PAGES };
typedef struct {
    GuestReport *report;
    uint16_t blocks[PAGES];
} Session;

// One fixed user arena. Allocation ownership is tracked in 64 KiB units.
static PpuStatus memory_call(Ppu *cpu, Session *session) {
    uint64_t *g=cpu->gpr;
    uint16_t *blocks=session->blocks;
    uint64_t arg=g[3];
    g[3]=0x80010002u; // CELL_EINVAL
    if (g[11]==352) {
        uint32_t available=0;
        for (unsigned i=0;i<PAGES;i++) if (!blocks[i]) available+=PAGE;
        if ((arg&3) || arg>cpu->size-8) return PPU_BAD_ADDRESS;
        ppu_write32(cpu,arg,HEAP);
        ppu_write32(cpu,arg+4,available);
    } else if (g[11]==349) {
        if (arg<RAM || arg>=RAM+HEAP || arg%PAGE) return PPU_OK;
        unsigned i=(unsigned)(arg-RAM)/PAGE, count=blocks[i];
        if (!count || count==UINT16_MAX) return PPU_OK;
        memset(blocks+i,0,count*sizeof(*blocks));
    } else {
        unsigned stride=g[4]==0x400 ? 16 : g[4]==0x200 ? 1 : 0;
        if (!stride || !arg || arg%(stride*PAGE)) return PPU_OK;
        if ((g[5]&3) || g[5]>cpu->size-4) return PPU_BAD_ADDRESS;
        g[3]=0x80010004u; // CELL_ENOMEM
        if (arg>HEAP) return PPU_OK;
        unsigned count=(unsigned)arg/PAGE;
        for (unsigned i=0;i+count<=PAGES;i+=stride) {
            unsigned j=0;
            while (j<count && !blocks[i+j]) ++j;
            if (j!=count) continue;
            uint32_t addr=RAM+i*PAGE;
            memset(cpu->memory+addr,0,(size_t)arg);
            memset(blocks+i,0xff,count*sizeof(*blocks));
            blocks[i]=(uint16_t)count;
            ppu_write32(cpu,g[5],addr);
            g[3]=0;
            break;
        }
        return PPU_OK;
    }
    g[3]=0;
    return PPU_OK;
}

static PpuStatus lv2(Ppu *cpu) {
    Session *session = cpu->user;
    GuestReport *r = session->report;
    uint64_t *g = cpu->gpr;
    r->syscall_id = g[11];
    switch (g[11]) {
    case 1: g[3]=1; return PPU_OK;
    case 348: case 349: case 352: return memory_call(cpu,session);
    case 22: // _sys_process_exit, single process only
        r->exited = 1;
        r->exit_code = (uint32_t)g[3];
        return PPU_STOP;
    case 403: { // sys_tty_write, bounded console capture
        uint64_t addr = g[4], len = g[5], written = g[6];
        if (g[3] > 15) return PPU_UNSUPPORTED;
        if (addr > cpu->size || len > cpu->size-addr ||
            written > cpu->size-4 || (written & 3)) return PPU_BAD_ADDRESS;
        size_t room = sizeof(r->tty)-1-r->length;
        for (size_t i=0; i<len && i<room; ++i) {
            unsigned c = cpu->memory[addr+i];
            r->tty[r->length++] = (c=='\n' || (c>=32 && c<127)) ? (char)c : '.';
        }
        r->tty[r->length] = 0;
        ppu_write32(cpu, written, (uint32_t)len);
        g[3] = 0;
        return PPU_OK;
    }
    default: return PPU_UNSUPPORTED;
    }
}

const char *guest_run_file(const char *path, GuestReport *r) {
    memset(r,0,sizeof *r);
    FILE *f = fopen(path,"rb");
    if (!f) return "Cannot open ELF";
    const char *error = "Invalid ELF size (max 16 MiB)";
    uint8_t *file = NULL, *ram = NULL;
    if (fseek(f,0,SEEK_END)) goto done;
    long n = ftell(f);
    if (n<64 || n>MAX_FILE || fseek(f,0,SEEK_SET)) goto done;
    error = "Insufficient memory";
    file = malloc((size_t)n);
    ram = calloc(1,RAM+HEAP);
    if (!file || !ram) goto done;
    error = "ELF read failed";
    if (fread(file,1,(size_t)n,f)!=(size_t)n) goto done;
    Elf64Status load = elf64_load_guest(file,(size_t)n,ram,RAM-STACK,&r->entry,&r->toc);
    if (load != ELF64_OK) {
        error = load == ELF64_RANGE ? "Segment or entry outside guest memory" :
                load == ELF64_FORMAT ? "Bad PPC64 ELF or entry descriptor" :
                "Requires static PPC64 ELF (no SELF or dynamic imports)";
        goto done;
    }
    free(file); file = NULL;
    Ppu cpu;
    ppu_init(&cpu,ram,RAM+HEAP,r->entry);
    cpu.gpr[1] = RAM-0x200;
    cpu.gpr[2] = r->toc;
    cpu.syscall_fn = lv2;
    Session session = {.report=r};
    cpu.user = &session;
    r->status = ppu_run(&cpu,1000000);
    r->steps = cpu.steps;
    r->pc = cpu.pc;
    ppu_read32(&cpu,cpu.pc,&r->opcode);
    error = NULL;
done:
    free(file); free(ram); fclose(f);
    return error;
}
