#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void patch(const char *path, long off, unsigned word) {
    FILE *f=fopen(path,"r+b");
    assert(f && !fseek(f,off,SEEK_SET));
    for (int i=3;i>=0;i--) assert(fputc((word>>(8*i))&255,f)!=EOF);
    assert(!fclose(f));
}
int main(int argc,char **argv) {
    GuestReport r;
    assert(argc==3 && !guest_run_file(argv[1],&r));
    printf("TTY: %sstatus=%s exit=%u pc=%08x op=%08x steps=%llu\n",r.tty,
           ppu_status(r.status),r.exit_code,r.pc,r.opcode,(unsigned long long)r.steps);
    assert(r.status==PPU_STOP && r.exited && r.exit_code==42 && r.steps==33);
    assert(r.toc==0x20000 && r.entry==0x10000);
    assert(!strcmp(r.tty,"Hello from the PPU on PS3NX2!\n"));
    // The test runner supplies a disposable copy.
    patch(argv[1],4096+5*4,0x39607fff);
    assert(!guest_run_file(argv[1],&r) && r.status==PPU_UNSUPPORTED && r.syscall_id==32767);
    patch(argv[1],4096+5*4,0x39600193);
    patch(argv[1],4096+2*4,0x3880ffff);
    assert(!guest_run_file(argv[1],&r) && r.status==PPU_BAD_ADDRESS && !r.length);
    patch(argv[1],4096,0x48000000);
    assert(!guest_run_file(argv[1],&r) && r.status==PPU_BUDGET && r.steps==1000000);
    patch(argv[1],8192,0x20000);
    assert(guest_run_file(argv[1],&r) && !r.steps);
    assert(!guest_run_file(argv[2],&r));
    printf("Threads: %s exit=%u pc=%08x op=%08x workers=%u switches=%u joins=%u steps=%llu\n",
           ppu_status(r.status),r.exit_code,r.pc,r.opcode,r.workers,r.switches,r.joins,
           (unsigned long long)r.steps);
    assert(r.status==PPU_STOP && r.exited && r.exit_code==42);
    assert(r.workers==7 && r.joins==7 && r.switches>=14);
    // A spinning parent must not starve workers or multiply the global budget.
    long first_start=4096+4*(7*12),first_join=first_start+4*(7*5);
    patch(argv[2],first_join,0x48000000);
    assert(!guest_run_file(argv[2],&r) && r.status==PPU_BUDGET);
    assert(r.steps==1000000 && r.switches>=14 && !r.exited);
    // Detach the first worker, then try to join it. Guest failure path exits 1.
    patch(argv[2],first_join,0xe8620020);
    patch(argv[2],first_join+4,0x3960002d);
    patch(argv[2],first_join+8,0x44000002);
    patch(argv[2],first_join+12,0xe8620020);
    patch(argv[2],first_join+16,0x38820060);
    patch(argv[2],first_join+20,0x3960002c);
    patch(argv[2],first_join+24,0x44000002);
    patch(argv[2],first_join+28,0x2c030000);
    patch(argv[2],first_join+32,0x41820008);
    patch(argv[2],first_join+36,0x38600001);
    patch(argv[2],first_join+40,0x39600016);
    patch(argv[2],first_join+44,0x44000002);
    assert(!guest_run_file(argv[2],&r) && r.exited && r.exit_code==1 && !r.joins);
    // Replace the first start with a join on a dormant thread.
    patch(argv[2],4096+4*(7*12),0xe8620020);
    patch(argv[2],4096+4*(7*12+1),0x38820060);
    patch(argv[2],4096+4*(7*12+2),0x3960002c);
    patch(argv[2],4096+4*(7*12+3),0x44000002);
    assert(!guest_run_file(argv[2],&r) && r.status==PPU_DEADLOCK && !r.exited);
    patch(argv[2],8192+16,0xfffffffc);
    assert(!guest_run_file(argv[2],&r) && r.status==PPU_BAD_ADDRESS && !r.workers);
    puts("PASS: PPU threads, yield, stack isolation, TLS, joins, deadlock and bad OPD");
    puts("PASS: unknown syscall, invalid TTY address, runaway loop and invalid OPD");
    return 0;
}
