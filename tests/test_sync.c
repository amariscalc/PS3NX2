// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
int main(int argc,char **argv) {
    GuestReport r;
    assert(argc==2 && !guest_run_file(argv[1],&r));
    fprintf(stderr,"SYNC: %s pc=%x sc=%llu exit=%u switches=%u joins=%u\n",
            ppu_status(r.status),r.pc,(unsigned long long)r.syscall_id,r.exit_code,r.switches,r.joins);
    assert(r.exited && r.exit_code==42 && r.joins==7 && r.switches>=15);
}
