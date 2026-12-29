// SPDX-License-Identifier: MIT
// Runs compiled guest laboratories. Each must print its line and exit with 42.
#include "guest.h"
#include "report.h"
#include <stdio.h>
#include <string.h>
static uint32_t blocks; static int peak;
static int audio(void *u,const int16_t *p) { (void)u; ++blocks; for (unsigned i=0;i<512;i++) { int v=p[i]<0?-p[i]:p[i]; if (v>peak) peak=v; } return 1; }
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) { (void)u; (void)p; (void)w; (void)h; (void)pitch; return 1; }
int main(int argc,char **argv) {
    int bad=0;
    for (int i=1;i<argc;i++) {
        static GuestReport r;
        GuestIO io={.budget=400000000,.unbounded=1,.audio=audio,.present=present};
        const char *error=guest_run_io(argv[i],"/tmp",&r,&io);
        const char *name=strrchr(argv[i],'/');
        if (error || !r.exited || r.exit_code!=42) { ++bad; printf("FAIL %s\n",argv[i]); report_write(stdout,&r,error); if (r.spu_error) printf("spu_error=%s\n",r.spu_error); continue; }
        printf("PASS: %-14s %s      %llu PPU, %llu SPU steps, %.0f%% / %.0f%% translated, %u DMA, %u atomics\n",name?name+1:argv[i],r.tty,(unsigned long long)r.steps,
            (unsigned long long)r.spu.steps,r.steps?100.0*(double)r.native_steps/(double)r.steps:0,r.spu.steps?100.0*(double)r.spu.native_steps/(double)r.spu.steps:0,r.spu.dma_commands,r.spu.atomics);
    }
    return bad!=0;
}
