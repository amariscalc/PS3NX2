// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FRAME=256*144*4 };
typedef struct {
    unsigned frame, zoom, center, changes, mode, different;
    uint8_t *reference;
} Probe;
static uint16_t buttons(void *user) {
    Probe *p=user;
    return p->zoom ? 64 : 0;
}
static int draw(void *user,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    Probe *q=user;
    assert(w==256 && h==144 && pitch==1024 && q->frame<240);
    unsigned center=guest_rgba(p+72*pitch+128*4);
    assert(center!=0xff29120au);
    q->changes+=q->center!=center;
    q->center=center;
    uint8_t *ref=q->reference+q->frame*FRAME;
    if (!q->mode) memcpy(ref,p,FRAME);
    else q->different+=memcmp(ref,p,FRAME)!=0;
    ++q->frame;
    return 1;
}
int main(int argc,char **argv) {
    assert(argc==10);
    uint8_t *reference=malloc(240*FRAME);
    assert(reference);
    for (unsigned i=0;i<10;i++) {
        Probe probe={.zoom=i==9,.mode=i,.reference=reference};
        GuestIO io={.user=&probe,.present=draw,.buttons=buttons};
        GuestReport r;
        const char *err=guest_run_io(argv[i==9?1:i+1],NULL,&r,&io);
        fprintf(stderr,"Mesh %u %s method=%x triangles=%u texels=%u clipped=%u frames=%u changes=%u exit=%u\n",
            i,err?err:ppu_status(r.status),r.last_method,r.triangles,r.texels,r.clipped,r.frames,probe.changes,r.exit_code);
        assert(!err);
        if (i==4 || i==5) {
            assert(r.status==PPU_BAD_ADDRESS && !r.frames && !r.exited);
            continue;
        }
        assert(r.exit_code==42 && r.exited && probe.frame==240 && probe.changes>50);
        unsigned vertices=i>=6 && i<=8?5760:8640;
        unsigned indices=i==2?0:vertices+((i==6 || i==7)?1200:0);
        assert(r.indices==indices && r.vertices==vertices && r.texels && r.texels==r.fragments);
        assert(probe.zoom?r.clipped>0:r.clipped==0);
        assert((i<3 || (i>=6 && i<=8))?probe.different==0:probe.different==240);
    }
    free(reference);
    puts("PASS: array and 16/32-bit indexed parity, filtering, zoom, clip and bounds");
}
