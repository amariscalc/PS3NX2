// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "guest.h"
#include "report.h"
#include "loader.h"
#include "self.h"
#include "iso9660.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
static uint64_t be(const uint8_t *p,unsigned n) { uint64_t v=0; while (n--) v=v<<8|*p++; return v; }
// Static dependency report of an executable the user supplies. Nothing is executed.
static int dependencies(const char *path,const char *disc) {
    IsoExtent boot={0};
    FILE *f=disc && !strncmp(path,"USRDIR/",7)?iso_open_member(disc,path,&boot):fopen(path,"rb");
    if (!f) { puts("dependencies=boot file cannot be opened"); return 2; }
    size_t n=(size_t)boot.size;
    long start=ftell(f);
    if (!n) { fseek(f,0,SEEK_END); n=(size_t)ftell(f); fseek(f,start,SEEK_SET); }
    uint8_t *file=n>64 && n<=256u<<20?malloc(n):NULL;
    int ok=file && fread(file,1,n,f)==n;
    fclose(f);
    if (!ok) { free(file); puts("dependencies=boot file cannot be read"); return 2; }
    if (self_detect(file,n)) {
        uint8_t *elf=NULL; size_t size=0;
        SelfStatus st=self_extract(file,n,&elf,&size);
        free(file);
        if (st!=SELF_OK) { printf("dependencies=%s\n",self_status(st)); return 2; }
        file=elf; n=size;
    }
    puts("\nSegments: type flags address file_bytes memory_bytes");
    uint64_t table=be(file+32,8); unsigned entry=(unsigned)be(file+54,2),count=(unsigned)be(file+56,2);
    for (unsigned i=0;i<count && entry>=56 && table<=n && (uint64_t)(i+1)*entry<=n-table;i++) {
        const uint8_t *h=file+table+(size_t)i*entry; unsigned flags=(unsigned)be(h+4,4);
        printf("  %08llX %c%c%c %08llX %9llu %9llu\n",(unsigned long long)be(h,4),flags&4?'r':'-',flags&2?'w':'-',flags&1?'x':'-',(unsigned long long)be(h+16,8),(unsigned long long)be(h+32,8),(unsigned long long)be(h+40,8));
    }
    static ExecImage image; static Linker link; static Ppu c;
    GuestMap *map=guest_map_create();
    if (!map || !guest_map_add(map,0x4ff00000,0x100000)) return 1;
    ppu_init(&c,NULL,0,0);
    c.map=map;
    const char *error=loader_exec(&c,file,n,&image,&link);
    free(file);
    if (error) { printf("loader=%s\n",error); return 2; }
    printf("loader=accepted entry=%08X toc=%08X tls_bytes=%u sdk=%08X\n",image.entry,image.toc,image.tls_size,image.sdk);
    static const char *names[]={"unknown NID","not implemented","not compatible","partial","complete"};
    unsigned total[5]={0},variables=0;
    char module[48]="";
    for (int pass=0;pass<2;pass++) for (unsigned i=0;i<link.import_count;i++) {
        const PrxImport *m=link.imports+i;
        if (m->variable) { variables+=!pass; continue; }
        const char *name; HleLevel level=hle_level(m->module,m->nid,&name);
        if (!pass) { ++total[level]; continue; }
        if (strcmp(module,m->module)) { snprintf(module,sizeof module,"%s",m->module); printf("\n%s\n",module); }
        printf("  %08X %-46s %s\n",m->nid,name?name:"",names[level]);
    }
    unsigned all=total[0]+total[1]+total[2]+total[3]+total[4];
    printf("\nImports: %u functions, %u variables. %u complete, %u partial, %u not implemented, %u not compatible, %u unknown.\n",all,variables,total[4],total[3],total[1],total[2],total[0]);
    puts("An import that is not provided stops the title only when it is called. Run with --run to see the first one.");
    loader_release(&link); guest_map_destroy(map);
    return 0;
}
int main(int argc,char **argv) {
    if (argc==3 && !strcmp(argv[2],"--deps")) { // a bare ELF or SELF, or an image
        size_t n=strlen(argv[1]);
        if (n<4 || (strcmp(argv[1]+n-4,".iso") && strcmp(argv[1]+n-4,".ISO"))) return dependencies(argv[1],NULL);
        Title *t=calloc(1,sizeof *t);
        if (!t) return 1;
        catalog_iso(t,argv[1]);
        printf("title=%s\nid=%s\nversion=%s\nstatus=%s\n",t->title,t->id,t->version,t->diagnostic);
        int rc=t->path[0]?dependencies(t->path,t->disc):2;
        free(t);
        return rc;
    }
    int run=argc==3 && !strcmp(argv[2],"--run");
    if (argc!=2 && !run) { fprintf(stderr,"Usage: %s game.iso [--run | --deps]   or   program.elf --deps\n",argv[0]); return 1; }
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
