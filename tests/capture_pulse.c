// SPDX-License-Identifier: MIT
// Capture a scripted three-round excerpt as consecutive PPM frames.
#include "guest.h"
#include <stdio.h>
static unsigned frame;
static uint16_t buttons(void *user) {
    (void)user;
    return frame<60?0x8000:frame<120?0x2000:0;
}
static int capture(void *user,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)user;
    if (frame%4==0) {
        printf("P6\n%u %u\n255\n",w,h);
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
            if (fwrite(p+y*pitch+4*x+1,1,3,stdout)!=3) return 0;
    }
    return ++frame<180;
}
int main(int argc,char **argv) {
    GuestReport r;
    GuestIO io={.present=capture,.buttons=buttons};
    return argc!=2 || guest_run_io(argv[1],NULL,&r,&io) || frame!=180 || ferror(stdout);
}
