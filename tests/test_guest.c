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
    assert(argc==2 && !guest_run_file(argv[1],&r));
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
    puts("PASS: unknown syscall, invalid TTY address, runaway loop and invalid OPD");
    return 0;
}
