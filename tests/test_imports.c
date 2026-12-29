#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// The runner passes a disposable Import Lab fixture.
int main(int argc,char **argv) {
    GuestReport r;
    assert(argc==3);
    const char *err=guest_run_disc(argv[1],argv[2],&r);
    printf("Import Lab %s imports=%u exit=%u steps=%llu pc=%x op=%x\n",
           err?err:ppu_status(r.status),r.imports,r.exit_code,
           (unsigned long long)r.steps,r.pc,r.opcode);
    assert(!err && r.exited && r.exit_code==83 && r.imports==4);
    assert(r.opens==1 && r.bytes==4 && !strcmp(r.module,"sys_fs"));
    FILE *f=fopen(argv[1],"r+b");
    assert(f && !fseek(f,8192+236,SEEK_SET));
    assert(fputc(0,f)!=EOF && !fclose(f));
    err=guest_run_disc(argv[1],argv[2],&r);
    assert(!err && r.status==PPU_UNSUPPORTED && !r.exited && r.opens==1 && r.bytes==4);
    assert(r.deferred==1 && !strcmp(r.missing_module,"sys_fs") && r.missing_nid==0x00b51f0d && r.missing_lr);
    // Replace the close call with a direct syscall. The unsupported slot is now unused.
    f=fopen(argv[1],"r+b");
    assert(f && !fseek(f,4096,SEEK_SET));
    unsigned char code[256];
    assert(fread(code,1,sizeof code,f)==sizeof code);
    unsigned i=0;
    for (;i+8<=sizeof code;i+=4) if (!memcmp(code+i,"\x81\x82\x00\xfc",4)) break;
    assert(i+8<=sizeof code && !fseek(f,4096+i,SEEK_SET));
    assert(fwrite("\x39\x60\x03\x24\x44\x00\x00\x02\x60\x00\x00\x00\x60\x00\x00\x00",1,16,f)==16);
    assert(!fclose(f));
    assert(!guest_run_disc(argv[1],argv[2],&r) && r.exited && r.exit_code==83 && r.deferred==1 && !r.missing_lr);
}
