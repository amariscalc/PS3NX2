// SPDX-License-Identifier: MIT
// Writes one frame of a guest program as a PPM:  shot <program> <frame> <out.ppm>
#include "guest.h"
#include <stdio.h>
#include <stdlib.h>
static unsigned want,at; static const char *path;
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)u;
    if (at++!=want) return 1;
    FILE *f=fopen(path,"wb");
    if (!f) return 0;
    fprintf(f,"P6 %u %u 255\n",w,h);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) fwrite(p+(size_t)y*pitch+4*x+1,1,3,f);
    fclose(f);
    return 0;
}
int main(int argc,char **argv) {
    static GuestReport r;
    if (argc<4) return 1;
    want=(unsigned)atoi(argv[2]); path=argv[3];
    GuestIO io={.storage=getenv("STORAGE"),.rsx_thread=getenv("THREADS")!=NULL,.present=present,.unbounded=1,.budget=4000000000u};
    const char *error=guest_run_io(argv[1],NULL,&r,&io);
    if (error || !r.cancelled) { fprintf(stderr,"%s %s exit %u after %u frames\n%s\n",error?error:ppu_status(r.status),r.rsx_error,r.exit_code,at,r.tty); return 1; }
    return 0;
}
