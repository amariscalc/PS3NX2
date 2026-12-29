#include "catalog.h"
#include "guest.h"
#include "loader.h"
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
    // One library with one unknown function, linked in a sparse address space.
    GuestMap *map=guest_map_create();
    assert(map && guest_map_add(map,VENEER_BASE,VENEER_SIZE) && guest_map_add(map,0x10000,65536));
    uint8_t *m=guest_map_at(map,0x10000,65536);
    ppu_init(&cpu,NULL,0,0);
    cpu.map=map;
    m[128]=44;m[135]=1;put(m+144,0x10000+200);put(m+148,0x10000+256);put(m+152,0x10000+300);
    memcpy(m+200,"cellDemo",9);put(m+256,0x12345678);
    static Linker link;
    assert(loader_link_imports(&cpu,&link,0x10080,0x100ac,0) && link.function_imports==1);
    assert(link.trap_count==1 && link.traps[0].nid==0x12345678 && !strcmp(link.traps[0].module,"cellDemo"));
    assert(m[300]==0x4f && m[301]==0xf0);
    put(m+148,0x1ffff);
    assert(!loader_link_imports(&cpu,&link,0x10080,0x100ac,0));
    loader_release(&link);
    guest_map_destroy(map);
    puts("PASS: catalog, SFO, PNG, VFS, PRX import linking");
}
