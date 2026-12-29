// SPDX-License-Identifier: MIT
// Runs on a PowerPC host or qemu-ppc64. Executes one instruction per record
// with a complete register image and writes back the architectural result.
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include "ppu_record.h"
extern uint32_t oracle_slot[];
void oracle_run(Record *);
__asm__(
".section .oracle,\"awx\",@progbits\n.align 4\n.globl .oracle_run\n.type .oracle_run,@function\n.oracle_run:\n"
"mflr 0\nstd 0,16(1)\nstdu 1,-1024(1)\n"
".irp r,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nstd \\r,(256+8*\\r)(1)\n.endr\n"
".irp r,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nstfd \\r,(512+8*\\r)(1)\n.endr\n"
"mfcr 0\nstw 0,8(1)\nmr 31,3\n"
"lfd 0," OFF_FPSCR "(31)\nmtfsf 255,0\n"
"li 30," OFF_VSCR "\nlvx 0,31,30\nmtvscr 0\n"
"li 30," OFF_VR "\n"
".irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nlvx \\r,31,30\naddi 30,30,16\n.endr\n"
".irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nlfd \\r,(" OFF_FPR "+8*\\r)(31)\n.endr\n"
"ld 0," OFF_CR "(31)\nmtcrf 255,0\nld 0," OFF_XER "(31)\nmtxer 0\nld 0," OFF_CTR "(31)\nmtctr 0\n"
".irp r,3,4,5,6,7,8,9,10,11,12\nld \\r,(8*\\r)(31)\n.endr\nld 0,0(31)\n"
".globl oracle_slot\noracle_slot:\nnop\n"
"std 0,0(31)\n.irp r,3,4,5,6,7,8,9,10,11,12\nstd \\r,(8*\\r)(31)\n.endr\n"
"mfcr 0\nstd 0," OFF_CR "(31)\nmfxer 0\nstd 0," OFF_XER "(31)\nmfctr 0\nstd 0," OFF_CTR "(31)\n"
".irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nstfd \\r,(" OFF_FPR "+8*\\r)(31)\n.endr\n"
"mffs 0\nstfd 0," OFF_FPSCR "(31)\n"
"li 30," OFF_VR "\n"
".irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nstvx \\r,31,30\naddi 30,30,16\n.endr\n"
"mfvscr 0\nli 30," OFF_VSCR "\nstvx 0,31,30\n"
"li 0,0\nstd 0,48(1)\nlfd 0,48(1)\nmtfsf 255,0\n"
"lwz 0,8(1)\nmtcrf 255,0\n"
".irp r,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nlfd \\r,(512+8*\\r)(1)\n.endr\n"
".irp r,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\nld \\r,(256+8*\\r)(1)\n.endr\n"
"addi 1,1,1024\nld 0,16(1)\nmtlr 0\nblr\n.previous\n"
".section .opd,\"aw\"\n.align 3\n.globl oracle_run\noracle_run: .quad .oracle_run,.TOC.@tocbase,0\n.previous\n");
static volatile int fault;
static void on_signal(int sig,siginfo_t *info,void *raw) {
    (void)info;
    ucontext_t *u=raw;
    fault=sig;
    u->uc_mcontext.gp_regs[32]+=4; // NIP: skip the instruction under test
}
int main(void) {
    struct sigaction a={.sa_sigaction=on_signal,.sa_flags=SA_SIGINFO};
    sigaction(SIGILL,&a,NULL);
    sigaction(SIGSEGV,&a,NULL);
    sigaction(SIGBUS,&a,NULL);
    sigaction(SIGTRAP,&a,NULL);
    unsigned char *mem=mmap((void*)TEST_MEMORY,65536,PROT_READ|PROT_WRITE,MAP_FIXED|MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (mem!=(void*)TEST_MEMORY) return 2;
    uintptr_t page=(uintptr_t)oracle_slot&~UINT64_C(65535);
    if (mprotect((void*)page,131072,PROT_READ|PROT_WRITE|PROT_EXEC)) return 3;
    static Record r __attribute__((aligned(16)));
    while (fread(&r,1,sizeof r,stdin)==sizeof r) {
        memcpy(mem,r.mem,sizeof r.mem);
        *(volatile uint32_t*)oracle_slot=(uint32_t)r.word;
        __asm__ volatile("dcbst 0,%0\nsync\nicbi 0,%0\nsync\nisync"::"r"(oracle_slot):"memory");
        fault=0;
        oracle_run(&r);
        r.fault=(uint64_t)fault;
        memcpy(r.mem,mem,sizeof r.mem);
        fwrite(&r,1,sizeof r,stdout);
    }
    return 0;
}
