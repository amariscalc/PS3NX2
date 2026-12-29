// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
static int draw(void *user,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)user;
    assert(w==160 && h==90 && pitch==640);
    assert(guest_rgba(p)==0xff902010u);
    const uint8_t *top=p+15*pitch+80*4,*left=p+72*pitch+28*4,*right=p+72*pitch+132*4;
    assert(top[1]>200 && left[2]>180 && right[3]>200);
    return 1;
}
int main(int argc,char **argv) {
    GuestIO io={.present=draw};
    GuestReport r;
    assert(argc==2 && !guest_run_io(argv[1],NULL,&r,&io));
    fprintf(stderr,"Triangle %s method=%x triangles=%u fragments=%u frames=%u exit=%u\n",
            ppu_status(r.status),r.last_method,r.triangles,r.fragments,r.frames,r.exit_code);
#ifdef PS3NX2_TEST_JIT
    assert(r.jit_steps==4);
#endif
    assert(r.triangles==2 && r.fragments==4398 && r.frames==240 && r.exit_code==42);
    FILE *f=fopen(argv[1],"r+b");
    assert(f && !fseek(f,8192+448,SEEK_SET) && fputc(0,f)!=EOF && !fclose(f));
    assert(!guest_run_io(argv[1],NULL,&r,&io) && r.status==PPU_UNSUPPORTED && !r.frames);
}
