// SPDX-License-Identifier: MIT
// Runs compiled guest laboratories. Each must print its line and exit with 42.
#include "guest.h"
#include "report.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static uint32_t blocks; static int peak;
static int audio(void *u,const int16_t *p) { (void)u; ++blocks; for (unsigned i=0;i<512;i++) { int v=p[i]<0?-p[i]:p[i]; if (v>peak) peak=v; } return 1; }
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) { (void)u; (void)p; (void)w; (void)h; (void)pitch; return 1; }
// A player that presses every button in turn, circles the sticks and ends with Start and Select.
static unsigned polls,rumbles; static int big,game,last;
static int pad(void *u,unsigned port,GuestPad *p) {
    (void)u;
    memset(p,0,sizeof *p);
    if (port) return 0;
    unsigned t=polls++;
    static const uint8_t ring[8][2]={{128,0},{218,38},{255,128},{218,218},{128,255},{38,218},{0,128},{38,38}};
    const uint8_t *a=ring[t/3%8],*b=ring[(t/3+3)%8];
    p->connected=1;
    if (game) { p->buttons=t==10?0x40:t==(unsigned)last?0x0800:0; p->sticks=(uint32_t)0x8080<<16|(uint32_t)b[0]<<8|b[1]; return 1; }
    p->buttons=t>=48 && t<54?0x0900:t<48?(uint16_t)(1u<<t/3):0;
    if (t>=48 && t%160<48) p->buttons|=0x0800;
    p->sticks=(uint32_t)a[0]<<24|(uint32_t)a[1]<<16|(uint32_t)b[0]<<8|b[1];
    return 1;
}
static void rumble(void *u,unsigned port,int small,uint8_t large) { (void)u; (void)port; (void)small; ++rumbles; if (large>big) big=large; }
static uint64_t wall(void *u) { (void)u; return platform_microseconds(); }
static void nap(void *u,uint32_t us) { (void)u; platform_sleep(us); }
int main(int argc,char **argv) {
    int bad=0;
    mkdir("/tmp/ps3nx2-labs",0777); mkdir("/tmp/ps3nx2-labs/dev_hdd0",0777);
    unsigned workers=getenv("SPU_WORKERS")?(unsigned)atoi(getenv("SPU_WORKERS")):0;
    for (int i=1;i<argc;i++) {
        static GuestReport r;
        GuestIO io={.spu_workers=workers,.budget=getenv("LANES")?UINT64_C(20000000000):400000000,.unbounded=1,.audio=audio,.present=present,.pad=strstr(argv[i],"PADS") || strstr(argv[i],"ARENA") || strstr(argv[i],"ENGINE")?pad:NULL,.rumble=rumble,.clock=strstr(argv[i],"AUDIO") || getenv("THREADS")?wall:NULL,.idle=nap,.storage="/tmp/ps3nx2-labs",.rsx_thread=getenv("THREADS")!=NULL,.audio_thread=getenv("THREADS")!=NULL,.firmware=getenv("FIRMWARE")!=NULL,.ppu_lanes=getenv("LANES")?(unsigned)atoi(getenv("LANES")):0};
        polls=0; last=strstr(argv[i],"ENGINE")?110:40; game=last==110 || strstr(argv[i],"ARENA");
        const char *error=guest_run_io(argv[i],"/tmp",&r,&io);
        // Programs that measure real time fail when the computer that runs the test is busy
        for (int again=0;again<2 && strstr(argv[i],"AUDIO") && !error && r.exit_code!=42;again++) { printf("      %s once more: %s\n",argv[i],r.tty); platform_sleep(500000); polls=0; error=guest_run_io(argv[i],"/tmp",&r,&io); }
        const char *name=strrchr(argv[i],'/');
        if (error || !r.exited || r.exit_code!=42 || r.native_steps>r.steps || r.spu.native_steps>r.spu.steps) { ++bad; printf("FAIL %s\n",argv[i]); report_write(stdout,&r,error); if (r.spu_error) printf("spu_error=%s\n",r.spu_error); continue; }
        printf("PASS: %-14s %s      %llu PPU, %llu SPU steps, %.0f%% / %.0f%% translated, %u DMA, %u atomics, %u workers\n",name?name+1:argv[i],r.tty,(unsigned long long)r.steps,
            (unsigned long long)r.spu.steps,r.steps?100.0*(double)r.native_steps/(double)r.steps:0,r.spu.steps?100.0*(double)r.spu.native_steps/(double)r.spu.steps:0,r.spu.dma_commands,r.spu.atomics,r.spu_workers);
    }
    printf("      %u audio blocks, peak %d, %u rumble commands up to %d\n",blocks,peak,rumbles,big);
    return bad!=0;
}
