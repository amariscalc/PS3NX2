// SPDX-License-Identifier: MIT
#include "elf64.h"
#include "ppu.h"
#include <string.h>

static uint16_t u16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t u32(const uint8_t *p) {
    return ((uint32_t)u16(p) << 16) | u16(p + 2);
}
static uint64_t u64(const uint8_t *p) {
    return ((uint64_t)u32(p) << 32) | u32(p + 4);
}
static int within(uint64_t off, uint64_t len, uint64_t limit) {
    return off <= limit && len <= limit - off;
}
typedef struct { uint64_t vaddr, offset, filesz, memsz; uint32_t flags; } Segment;
static Elf64Status load(const uint8_t *f, size_t n, uint8_t *ram,
                          size_t ram_size, uint32_t *entry, uint32_t *toc, ElfLayout *plan) {
    if (!f || (!ram && !plan) || !entry || n < 64 || memcmp(f, "\x7f" "ELF", 4) ||
        f[4] != 2 || f[5] != 2 || f[6] != 1 || u32(f+20) != 1 ||
        u16(f+52) != 64) return ELF64_FORMAT;
    // ET_EXEC, EM_PPC64. Static images only.
    if (u16(f+16) != 2 || u16(f+18) != 21) return ELF64_UNSUPPORTED;
    uint64_t start = u64(f+24), phoff = u64(f+32);
    uint16_t entsz = u16(f+54), count = u16(f+56);
    if (entsz != 56 || count == 0 || count > 32 ||
        !within(phoff, (uint64_t)count * entsz, n)) return ELF64_FORMAT;
    if ((start & 3) || start > UINT32_MAX) return ELF64_RANGE;
    Segment list[32];
    ElfLayout layout={.image_size=ELF_IMAGE_MIN};
    int seen_tls=0;
    size_t used = 0;
    int entry_ok = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *p = f + (size_t)(phoff + i * (uint64_t)entsz);
        uint32_t type = u32(p);
        if (type == 2 || type == 3) return ELF64_UNSUPPORTED; // DYNAMIC / INTERP
        if (type==7 && plan) {
            uint64_t off=u64(p+8),bytes=u64(p+32),total=u64(p+40),align=u64(p+48);
            if (seen_tls++ || bytes>total || total>256*1024 || !within(off,bytes,n) ||
                off>UINT32_MAX || align>65536 || (align && (align&(align-1)))) return ELF64_FORMAT;
            layout.tls_offset=(uint32_t)off;
            layout.tls_file=(uint32_t)bytes;
            layout.tls_size=(uint32_t)total;
        }
        if (type != 1) continue; // only PT_LOAD
        Segment s = {u64(p+16),u64(p+8),u64(p+32),u64(p+40),u32(p+4)};
        if (s.filesz > s.memsz || !within(s.offset,s.filesz,n) ||
            !within(s.vaddr,s.memsz,ram_size) ||
            !within(s.vaddr,s.memsz,UINT64_C(0x100000000))) return ELF64_RANGE;
        if (!s.memsz) continue;
        for (size_t j=0;j<used;++j)
            if (s.vaddr < list[j].vaddr + list[j].memsz &&
                list[j].vaddr < s.vaddr + s.memsz) return ELF64_UNSUPPORTED;
        if ((s.flags & 1) && s.filesz >= 4 &&
            start >= s.vaddr && start-s.vaddr <= s.filesz-4) entry_ok = 1;
        if (plan && s.vaddr+s.memsz>layout.image_size)
            layout.image_size=(uint32_t)((s.vaddr+s.memsz+0xfffff)&~UINT64_C(0xfffff));
        list[used++] = s;
    }
    // A PPU function descriptor is a pair of BE32 words (entry, r2).
    // OSABI CELL_LV2 (102) can put descriptors in executable segments.
    uint32_t rtoc = 0;
    if (toc && (!entry_ok || f[7] == 102)) {
        entry_ok = 0;
        for (size_t i=0;i<used;i++) {
            Segment d = list[i];
            if (start < d.vaddr || !within(start-d.vaddr,8,d.filesz)) continue;
            const uint8_t *desc = f+d.offset+(start-d.vaddr);
            uint32_t target = u32(desc);
            rtoc = u32(desc+4);
            if ((target & 3) || rtoc >= ram_size) return ELF64_RANGE;
            for (size_t j=0;j<used;j++) {
                Segment t = list[j];
                if ((t.flags&1) && target >= t.vaddr && within(target-t.vaddr,4,t.filesz)) {
                    entry_ok = 1;
                    start = target;
                    break;
                }
            }
            break;
        }
    }
    if (!entry_ok) return ELF64_FORMAT;
    if (plan) {
        if (rtoc>=layout.image_size) return ELF64_RANGE;
        *plan=layout;
        return ELF64_OK;
    }
    if (toc) *toc = rtoc;
    // All validation precedes mutation.
    for (size_t i=0;i<used;++i) {
        Segment s = list[i];
        memset(ram+(size_t)s.vaddr,0,(size_t)s.memsz);
        memcpy(ram+(size_t)s.vaddr,f+(size_t)s.offset,(size_t)s.filesz);
    }
    *entry = (uint32_t)start;
    return ELF64_OK;
}

// Validate the full image and entry descriptor before allocating guest memory.
Elf64Status elf64_layout(const uint8_t *file,size_t size,ElfLayout *layout) {
    uint32_t pc,toc;
    if (!layout) return ELF64_FORMAT;
    return load(file,size,NULL,ELF_IMAGE_LIMIT,&pc,&toc,layout);
}
Elf64Status elf64_load_ppc(const uint8_t *f,size_t n,uint8_t *ram,size_t size,uint32_t *entry) {
    return load(f,n,ram,size,entry,NULL,NULL);
}
Elf64Status elf64_load_guest(const uint8_t *f,size_t n,uint8_t *ram,size_t size,
                             uint32_t *entry,uint32_t *toc) {
    if (!toc) return ELF64_FORMAT;
    return load(f,n,ram,size,entry,toc,NULL);
}

// A synthetic, direct-entry ELF with li r3,42; blr.
static const uint8_t fixture[] = {
    0x7f,0x45,0x4c,0x46,0x02,0x02,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x02,0x00,0x15,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x40,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x40,0x00,0x38,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x05,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x80,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x08,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x04,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x38,0x60,0x00,0x2a,0x4e,0x80,0x00,0x20,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
};
int elf64_selftest(void) {
    uint8_t ram[64];
    memset(ram,0xa5,sizeof(ram));
    uint32_t entry = 0;
    if (elf64_load_ppc(fixture,sizeof(fixture),ram,sizeof(ram),&entry) != ELF64_OK ||
        entry != 16 || ram[24] != 0 || ram[31] != 0 || ram[32] != 0xa5) return 0;
    Ppu cpu;
    ppu_init(&cpu,ram,sizeof(ram),entry);
    if (ppu_run(&cpu,4) != PPU_STOP || cpu.gpr[3] != 42) return 0;
    uint8_t bad[sizeof(fixture)], before[sizeof(ram)];
    memcpy(before,ram,sizeof(ram));
    memcpy(bad,fixture,sizeof(bad));
    bad[103]=0xff; // file size exceeds memory size
    entry=77;
    if (elf64_load_ppc(bad,sizeof(bad),ram,sizeof(ram),&entry) != ELF64_RANGE ||
        entry!=77 || memcmp(before,ram,sizeof(ram))) return 0;
    if (elf64_load_ppc(fixture,65,ram,sizeof(ram),&entry) != ELF64_FORMAT ||
        entry!=77 || memcmp(before,ram,sizeof(ram))) return 0;
    return 1;
}

// Inspect the process PRX parameter segment after mapping a static executable.
// PSL1GHT libsysfs exports. Only calls implemented by the read-only VFS.
#include "guest_io.h"
static unsigned import_call(const char *module,uint32_t id) {
    if (!strcmp(module,"cellGcmSys")) {
        switch(id) {
        case 0x21ac3697: return GCM_TO_OFFSET;
        case 0x2a6fba9c: return GCM_TO_ADDRESS;
        case 0x93806525: return GCM_CURRENT;
        case 0x15bae46b: return GCM_INIT;
        case 0xe315a0b2: return GCM_CONFIG;
        case 0xa53d12ae: return GCM_BUFFER;
        case 0xdc09357e: return GCM_FLIP;
        case 0x4ae8d215: return GCM_MODE;
        case 0x72a577ce: return GCM_STATUS;
        case 0xb2e761d4: return GCM_RESET;
        case 0x983fb9aa: return GCM_WAIT;
        default: return 0;
        }
    }
    if (!strcmp(module,"cellAudio")) {
        switch(id) {
        case 0x0b168f92: return AUDIO_INIT;
        case 0xca5ac370: return AUDIO_QUIT;
        case 0xcd7bc431: return AUDIO_OPEN;
        case 0x89be28f2: return AUDIO_START;
        case 0x5b1e2c73: return AUDIO_STOP;
        case 0x4129fe2d: return AUDIO_CLOSE;
        case 0xdab029aa: return AUDIO_ADD;
        case 0x9e4b1db8: return AUDIO_ADD2;
        case 0x832df17e: return AUDIO_ADD6;
        default: return 0;
        }
    }
    if (!strcmp(module,"sys_io")) {
        switch(id) {
        case 0xa703a51d: return PAD_INFO2;
        case 0x1cf98800: return PAD_INIT;
        case 0x8b72cda1: return PAD_READ;
        case 0x4d9b75d5: return PAD_END;
        default: return 0;
        }
    }
    if (!strcmp(module,"sys_libc")) {
        switch (id) {
        case 0x5909e3c4: return LIBC_SET;
        case 0x831d70a5: return LIBC_COPY;
        case 0x5b162b7f: return LIBC_MOVE;
        case 0xc3e14cbe: return LIBC_COMPARE;
        default: return 0;
        }
    }
    if (strcmp(module,"sys_fs")) return 0;
    switch(id) {
    case 0x718bf5f8: return 801;
    case 0x4d5ff8e2: return 802;
    case 0x2cb51f0d: return 804;
    case 0x7de6dced: return 808;
    case 0xef3efa34: return 809;
    case 0xa397d042: return 818;
    default: return 0;
    }
}
typedef struct { uint32_t slot,call; } Binding;
typedef struct { Binding list[128]; unsigned used; PrxDeferred *deferred; } Plan;
static int writable_slot(const uint8_t *f,unsigned count,uint32_t slot) {
    if(!slot || (slot&3)) return 0;
    for(unsigned i=0;i<count;i++) {
        const uint8_t *h=f+u64(f+32)+56*i;
        uint64_t start=u64(h+16);
        if(u32(h)==1 && (u32(h+4)&2) && slot>=start &&
           within(slot-start,4,u64(h+40))) return 1;
    }
    return 0;
}
static int inspect(const uint8_t *f,size_t n,const uint8_t *ram,size_t size,
                  unsigned *imports,char module[48],uint32_t *nid,Plan *plan) {
    if(n<64 || u16(f+54)!=56) return 0;
    uint64_t ph=u64(f+32);
    unsigned count=u16(f+56);
    if(count>32 || !within(ph,56u*count,n)) return 0;
    for(unsigned i=0;i<count;i++) {
        const uint8_t *h=f+ph+i*56;
        if(u32(h)!=0x60000002 || !u64(h+32)) continue;
        uint64_t addr=u64(h+16);
        if(u64(h+32)<32 || !within(addr,32,size)) return 0;
        const uint8_t *prx=ram+addr;
        if(u32(prx+4)!=0x1b434cec) return 0;
        uint32_t off=u32(prx+24),end=u32(prx+28);
        if(end<off || end>size || end-off>65536) return 0;
        while(off<end) {
            const uint8_t *lib=ram+off;
            unsigned step=lib[0] ? lib[0] : 44;
            if(step<28 || step>end-off) return 0;
            unsigned funcs=u16(lib+6),vars=u16(lib+8)+u16(lib+10);
            uint32_t name=u32(lib+16),ids=u32(lib+20);
            if(name>=size || (funcs && !within(ids,4u*funcs,size))) return 0;
            if(!*imports && (funcs||vars)) {
                unsigned k=0;
                for(; k<47 && k<size-name && ram[name+k];k++) {
                    unsigned c=ram[name+k];
                    module[k]=c>=32 && c<127 ? (char)c : '?';
                }
                module[k]=0;
                *nid=funcs?u32(ram+ids):0;
            }
            if(funcs+vars>1000000u-*imports) return 0;
            *imports+=funcs+vars;
            if(plan && (funcs || vars)) {
                uint32_t slots=u32(lib+24);
                if(vars || funcs>128-plan->used || !memchr(ram+name,0,size-name<48?size-name:48) || !within(slots,4u*funcs,size)) return 0;
                for(unsigned j=0;j<funcs;j++) {
                    Binding b={slots+4*j,import_call((const char *)ram+name,u32(ram+ids+4*j))};
                    if(!writable_slot(f,count,b.slot)) return 0;
                    if(!b.call) {
                        if (!plan->deferred) return 0;
                        unsigned index=plan->deferred->count++;
                        PrxFunction *fn=plan->deferred->functions+index;
                        fn->nid=u32(ram+ids+4*j);
                        for (unsigned k=0;k<47 && ram[name+k];k++) {
                            unsigned ch=ram[name+k];
                            fn->module[k]=ch>=32 && ch<127?(char)ch:'?';
                        }
                        b.call=PRX_TRAP+index;
                    }
                    for(unsigned k=0;k<plan->used;k++)
                        if(plan->list[k].slot==b.slot) return 0;
                    plan->list[plan->used++]=b;
                }
            }
            off+=step;
        }
    }
    return 1;
}

int elf64_imports(const uint8_t *f,size_t n,const uint8_t *ram,size_t size,
                  unsigned *imports,char module[48],uint32_t *nid) {
    return inspect(f,n,ram,size,imports,module,nid,NULL);
}

// Called after mapping. Reserve one page above the image for guest OPDs and
// syscall veneers. Commit only after every import has been resolved.
int elf64_link_fs(const uint8_t *f,size_t n,uint8_t *ram,size_t size,uint32_t toc) {
    return elf64_link_guest(f,n,ram,size,toc,NULL);
}
int elf64_link_guest(const uint8_t *f,size_t n,uint8_t *ram,size_t size,uint32_t toc,PrxDeferred *deferred) {
    if (deferred) memset(deferred,0,sizeof *deferred);
    Plan plan={.deferred=deferred};
    unsigned imports=0;
    char name[48];
    uint32_t id;
    if(size<4096 || size>UINT32_MAX || (size&3) ||
       !inspect(f,n,ram,size-4096,&imports,name,&id,&plan) || !plan.used) return 0;
    Ppu cpu;
    ppu_init(&cpu,ram,size,0);
    for(unsigned i=0;i<plan.used;i++) {
        uint32_t opd=(uint32_t)size-4096+i*32;
        ppu_write32(&cpu,plan.list[i].slot,opd);
        ppu_write32(&cpu,opd,opd+8);
        ppu_write32(&cpu,opd+4,toc);
        ppu_write32(&cpu,opd+8,0x39600000u|plan.list[i].call);
        ppu_write32(&cpu,opd+12,0x44000002u);
        ppu_write32(&cpu,opd+16,0x4e800020u);
    }
    return 1;
}
