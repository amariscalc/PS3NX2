// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
static int sink(void *user,const int16_t *p) {
    unsigned *count=user;
    unsigned channel=*count>=64;
    assert(p[32+channel]==3276 && p[96+channel]==-3276);
    for (unsigned i=0;i<256;i++) assert(!p[2*i+1-channel]);
    ++*count;
    return 1;
}
int main(int argc,char **argv) {
    unsigned count=0;
    GuestIO io={.user=&count,.audio=sink};
    GuestReport r;
    assert(argc==2 && !guest_run_io(argv[1],NULL,&r,&io));
    assert(r.exited && r.exit_code==42 && count==128 && r.audio_blocks==128);
    puts("PASS: cellAudio stereo port, 32768 PCM frames, left then right");
}
