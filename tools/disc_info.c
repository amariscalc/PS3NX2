// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "guest.h"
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
        GuestReport r;
        const char *err=guest_run_disc(t->path,t->disc,&r);
        printf("engine=portable\nresult=%s\nimports=%u\nfirst_module=%s\nfirst_nid=%08x\n",
            err?err:ppu_status(r.status),r.imports,r.module,r.nid);
        printf("pc=%08x\nopcode=%08x\nlast_syscall=%llu\nsteps=%llu\nframes=%u\nopens=%u\nbytes=%u\nexited=%d\nexit=%u\n",
            r.pc,r.opcode,(unsigned long long)r.syscall_id,(unsigned long long)r.steps,
            r.frames,r.opens,r.bytes,r.exited,r.exit_code);
        printf("image_bytes=%u\narena_bytes=%u\ntls_bytes=%u\n",r.image_size,r.arena_size,r.tls_size);
        printf("prx_deferred=%u\nmissing_module=%s\nmissing_nid=%08x\nreturn_pc=%08x\n",
            r.deferred,r.missing_module,r.missing_nid,r.missing_lr);
        if (err || !r.exited) rc=3;
    }
    free(t);
    return rc;
}
