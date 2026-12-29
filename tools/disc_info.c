// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "guest.h"
#include "report.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv) {
    int run=argc==3 && !strcmp(argv[2],"--run");
    if (argc!=2 && !run) { fprintf(stderr,"Usage: %s game.iso [--run]\n",argv[0]); return 1; }
    Title *t=calloc(1,sizeof *t);
    if (!t) return 1;
    catalog_iso(t,argv[1]);
    printf("volume_bytes=%llu\ntitle=%s\nid=%s\nversion=%s\ncover=%d\nboot=%s\nboot_bytes=%llu\nstatus=%s\n",
        (unsigned long long)t->volume_bytes,t->title,t->id,t->version,t->image,t->path,
        (unsigned long long)t->boot_bytes,t->diagnostic);
    fputs(t->boot_report,stdout);
    if (run && !t->runnable) puts("execution=not_started");
    int rc=t->runnable?0:2;
    if (run && t->runnable) {
        static GuestReport r;
        // Bounded, but long enough to get through a title's startup code.
        const GuestIO io={.budget=UINT64_C(2000000000),.unbounded=1};
        const char *err=guest_run_io(t->path,t->disc,&r,&io);
        report_write(stdout,&r,err);
        if (err || !r.exited) rc=3;
    }
    free(t);
    return rc;
}
