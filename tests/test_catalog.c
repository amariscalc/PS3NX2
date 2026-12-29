#include "catalog.h"
#include "guest.h"
#include "elf64.h"
#include "vfs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static Title list[CATALOG_MAX];
static void put(uint8_t *p,uint32_t v) {
    p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
int main(int argc,char **argv) {
    assert(argc==2 && catalog_scan(list,argv[1])==1);
    Title *t=list;
    assert(!strcmp(t->title,"Aurora Lab") && !strcmp(t->id,"NX2DEMO01"));
    assert(t->image && t->runnable && !strcmp(t->version,"00.53"));
    GuestReport r;
    assert(!guest_run_disc(t->path,t->disc,&r));
    printf("VFS %u opens / %u bytes / exit %u / %llu steps\n",r.opens,r.bytes,r.exit_code,(unsigned long long)r.steps);
    assert(r.exited && r.exit_code==83 && r.opens==1 && r.bytes==4);
    assert(!guest_run_file(t->path,&r) && !r.opens && r.exit_code==1);
    uint8_t bad[20]={0,80,83,70};
    bad[16]=255;
    assert(!parse_sfo(t,bad,sizeof bad));
    uint8_t ram[512]={0};
    Ppu cpu;
    ppu_init(&cpu,ram,sizeof ram,0);
    Vfs fs={.disc=t->disc};
    strcpy((char*)ram,"/dev_bdvd/PS3_GAME/../file");
    cpu.gpr[11]=801;cpu.gpr[5]=128;
    assert(vfs_call(&cpu,&fs)==PPU_OK && cpu.gpr[3]==0x80010029);
    cpu.gpr[3]=0;cpu.gpr[4]=1;
    assert(vfs_call(&cpu,&fs)==PPU_OK && cpu.gpr[3]==0x80010029);
    uint8_t elf[120]={0};
    elf[39]=64;elf[55]=56;elf[57]=1;
    put(elf+64,0x60000002);put(elf+84,64);put(elf+100,40);
    put(ram+68,0x1b434cec);put(ram+88,128);put(ram+92,172);
    ram[128]=44;ram[135]=1;put(ram+144,200);put(ram+148,256);
    memcpy(ram+200,"cellDemo",9);put(ram+256,0x12345678);
    unsigned count=0;uint32_t nid=0;char name[48]={0};
    assert(elf64_imports(elf,sizeof elf,ram,sizeof ram,&count,name,&nid));
    assert(count==1 && nid==0x12345678 && !strcmp(name,"cellDemo"));
    put(ram+148,511);
    assert(!elf64_imports(elf,sizeof elf,ram,sizeof ram,&count,name,&nid));
    puts("PASS: catalog, SFO, PNG, VFS, PRX import inspection");
}
