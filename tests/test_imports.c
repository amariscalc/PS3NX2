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
    assert(err && !strcmp(err,"PRX imports unresolved") && !r.steps && !r.opens);
}
