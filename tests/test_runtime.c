// SPDX-License-Identifier: MIT
// Runs the compiled title from every supported container and checks its
// computation against the same kernels built for this host.
#include "catalog.h"
#include "guest.h"
#include "loader.h"
#include "self.h"
#include "title/kernels.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void show(const GuestReport *r,const char *err) {
    fprintf(stderr,"%s pc=%08x op=%08x lr=%08x exit=%u steps=%llu sc=%llu missing=%s/%08x prx=%s %s\n%s",err?err:ppu_status(r->status),
        r->pc,r->opcode,r->lr,r->exit_code,(unsigned long long)r->steps,(unsigned long long)r->syscall_id,r->missing_module,r->missing_nid,
        r->module_path,r->module_error?r->module_error:"",r->tty);
}
static uint8_t *slurp(const char *path,size_t *n) {
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END));
    *n=(size_t)ftell(f);
    rewind(f);
    uint8_t *p=malloc(*n);
    assert(p && fread(p,1,*n,f)==*n);
    fclose(f);
    return p;
}
static uint64_t now(void *user) { return *(uint64_t*)user+=7; }
static void idle(void *user,uint32_t us) { *(uint64_t*)user+=us; }
static int running(void *user) { (void)user; return 1; }
static int stop(void *user) { return --*(int*)user>0; }
int main(int argc,char **argv) {
    assert(argc==2);
    char expected[64],path[700],disc[600];
    snprintf(expected,sizeof expected,"KERNELS %016llx\n",(unsigned long long)kernels());
    static GuestReport r;
    uint64_t steps=0;
    static const char *const files[]={"title.elf","title.self","title.zself","title.iso"};
    for (unsigned i=0;i<4;i++) {
        snprintf(path,sizeof path,"%s/%s",argv[1],files[i]);
        snprintf(disc,sizeof disc,"%s/disc/PS3_GAME",argv[1]);
        static Title t;
        if (i==3) { // through the catalog, as the console starts it
            catalog_iso(&t,path);
            assert(t.runnable && !strcmp(t.diagnostic,"Development SELF candidate"));
            strcpy(disc,path);
            strcpy(path,t.path);
        }
        uint64_t clock=0;
        GuestIO io={.user=&clock,.budget=UINT64_MAX,.unbounded=1,.clock=i==1?now:NULL,.idle=idle,.poll=running};
        const char *err=guest_run_io(path,disc,&r,&io);
        if (err || !r.exited || r.exit_code!=42 || strcmp(r.tty,expected)) show(&r,err);
        assert(!err && r.exited && r.exit_code==42 && !strcmp(r.tty,expected));
        assert(r.container==(i>0) && r.modules==1 && r.sdk==0x00340001 && r.workers==4 && r.imports==49);
        assert(r.hle_imports==47 && r.deferred==1 && r.opens==1 && r.bytes==8);
        assert(r.arena_size<4u*1024*1024);
        if (!i) steps=r.steps;
        else if (i!=1) assert(r.steps==steps || i==3);
    }
    printf("PASS: compiled title from ELF, SELF, zlib SELF and ISO: %llu instructions, %llu service calls, %u native blocks\n",
        (unsigned long long)steps,(unsigned long long)r.calls,r.jit_blocks);
    // Cancellation through the host poll.
    snprintf(path,sizeof path,"%s/title.elf",argv[1]);
    snprintf(disc,sizeof disc,"%s/disc/PS3_GAME",argv[1]);
    int left=1;
    GuestIO io={.user=&left,.budget=UINT64_MAX,.unbounded=1,.poll=stop};
    assert(!guest_run_io(path,disc,&r,&io) && r.cancelled && !r.exited);
    // Encrypted containers are identified and left alone.
    snprintf(path,sizeof path,"%s/encrypted.self",argv[1]);
    const char *err=guest_run_disc(path,disc,&r);
    assert(err && !strcmp(err,self_status(SELF_ENCRYPTED)) && !r.steps);
    // Damaged containers and modules fail cleanly. Every byte of the headers and
    // a sample of the payload is flipped in turn.
    size_t n,m;
    snprintf(path,sizeof path,"%s/title.zself",argv[1]);
    uint8_t *file=slurp(path,&n);
    unsigned rejected=0,tried=0;
    for (size_t i=0;i<n;i+=i<1024?1:97) {
        uint8_t old=file[i],*elf=NULL;
        file[i]^=0x55;
        ++tried;
        if (self_extract(file,n,&elf,&m)!=SELF_OK) ++rejected;
        else {
            Ppu c; ExecImage image; Linker link; memset(&link,0,sizeof link);
            ppu_init(&c,NULL,0,0);
            c.map=guest_map_create();
            assert(c.map && guest_map_add(c.map,VENEER_BASE,VENEER_SIZE));
            loader_exec(&c,elf,m,&image,&link);
            loader_release(&link);
            guest_map_destroy(c.map);
        }
        free(elf);
        file[i]=old;
    }
    for (size_t k=0;k<n;k+=53) { uint8_t *elf=NULL; assert(self_extract(file,k,&elf,&m)!=SELF_OK); free(elf); }
    free(file);
    snprintf(path,sizeof path,"%s/USRDIR/MODULE.PRX",disc);
    file=slurp(path,&n);
    unsigned loaded=0;
    for (size_t i=0;i<n;i++) {
        uint8_t old=file[i];
        file[i]^=0xff;
        Ppu c; Linker link; PrxModule *module; memset(&link,0,sizeof link);
        ppu_init(&c,NULL,0,0);
        c.map=guest_map_create();
        assert(c.map && guest_map_add(c.map,VENEER_BASE,VENEER_SIZE));
        uint64_t base=c.map->committed;
        if (!loader_prx(&c,&link,file,n,"x",0x20000000,0x40000000,&module)) { ++loaded; loader_unload(&c,&link,module); }
        assert(c.map->committed==base); // nothing leaks on failure or unload
        loader_release(&link);
        guest_map_destroy(c.map);
        file[i]=old;
    }
    free(file);
    printf("PASS: encrypted SELF refused, %u/%u damaged containers rejected, %zu damaged modules contained (%u still loadable)\n",rejected,tried,n,loaded);
}
