// SPDX-License-Identifier: MIT
// The same programs on one thread and on several. Output, exit code, frame count
// and every presented pixel have to agree. ROUNDS repeats the threaded runs.
#include "guest.h"
#include "report.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { FRAMES=700 };
typedef struct { uint64_t hash[FRAMES]; unsigned count; } Film;
static uint64_t wall(void *u) { (void)u; return platform_microseconds(); }
static void nap(void *u,uint32_t us) { (void)u; platform_sleep(us); }
static int limit;
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    Film *f=u;
    uint64_t k=1469598103934665603u;
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) { uint32_t v; memcpy(&v,p+(size_t)y*pitch+4*x,4); k=(k^v)*1099511628211u; }
    if (f->count<FRAMES) f->hash[f->count]=k;
    ++f->count;
    return !limit || f->count<(unsigned)limit;
}
static int run(const char *path,int threads,unsigned workers,GuestReport *r,Film *f,double *seconds) {
    f->count=0;
    GuestIO io={.user=f,.present=present,.budget=4000000000u,.unbounded=1,.wall=wall,.idle=nap,.rsx_thread=threads,.spu_workers=workers};
    uint64_t t=platform_microseconds();
    const char *error=guest_run_io(path,"/tmp",r,&io);
    *seconds=(double)(platform_microseconds()-t)/1e6;
    if (error) { printf("%s: %s\n",path,error); return 0; }
    return 1;
}
int main(int argc,char **argv) {
    static GuestReport one,many;
    static Film a,b;
    int bad=0;
    unsigned rounds=getenv("ROUNDS")?(unsigned)atoi(getenv("ROUNDS")):3;
    if (getenv("LIMIT")) limit=atoi(getenv("LIMIT"));
    for (int i=1;i<argc;i++) {
        const char *name=strrchr(argv[i],'/'); name=name?name+1:argv[i];
        double s1,s2,best=1e9;
        if (!run(argv[i],0,0,&one,&a,&s1)) { ++bad; continue; }
        unsigned differ=0,wrong=0;
        for (unsigned k=0;k<rounds;k++) {
            if (!run(argv[i],1,1+k%4,&many,&b,&s2)) { ++wrong; continue; }
            if (s2<best) best=s2;
            if (one.exited!=many.exited || one.exit_code!=many.exit_code || one.cancelled!=many.cancelled || strcmp(one.tty,many.tty) || (!limit && a.count!=b.count)) {
                ++wrong;
                if (wrong==1) { printf("      %s: exit %d %u / %d %u, frames %u / %u, %s, PC %08X %s\n",name,one.exited,one.exit_code,many.exited,many.exit_code,a.count,b.count,ppu_status(many.status),(unsigned)many.pc,many.rsx_error); }
            }
            unsigned n=a.count<b.count?a.count:b.count;
            if (n>FRAMES) n=FRAMES;
            for (unsigned j=0;j<n;j++) differ+=a.hash[j]!=b.hash[j];
        }
        bad+=wrong || differ;
        printf("%s: %-14s %u frames, %u runs with 1 to 4 SPU workers and an RSX thread: %u wrong, %u frames differ, %.2f s / %.2f s\n",wrong || differ?"FAIL":"PASS",name,a.count,rounds,wrong,differ,s1,best);
    }
    platform_parallel_stop();
    return bad!=0;
}
