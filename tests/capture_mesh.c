// SPDX-License-Identifier: MIT
// Emit one raw PPM image from an actual guest flip, for README captures.
#include "guest.h"
#include <stdio.h>
#include <stdlib.h>
static unsigned frame,target;
static uint16_t buttons(void *user) { return user?64:0; }
static int capture(void *user,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)user;
    if (frame++!=target) return 1;
    printf("P6\n%u %u\n255\n",w,h);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
        fwrite(p+y*pitch+4*x+1,1,3,stdout);
    return 0;
}
int main(int argc,char **argv) {
    if (argc<3) return 1;
    target=(unsigned)strtoul(argv[2],NULL,10);
    GuestReport r;
    GuestIO io={.user=argc>3?argv:NULL,.present=capture,.buttons=buttons};
    return guest_run_io(argv[1],NULL,&r,&io) || frame<=target || ferror(stdout);
}
