// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "guest.h"
#include "vfs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static Title list[CATALOG_MAX];
static void check_reads(const Title *t) {
    uint8_t bytes[512]={0};
    strcpy((char *)bytes+4,"/dev_bdvd/PS3_GAME/USRDIR/AURORA.DAT");
    Ppu c;
    ppu_init(&c,bytes,sizeof bytes,0);
    Vfs fs={.disc=t->disc};
    c.gpr[11]=801;c.gpr[3]=4;c.gpr[5]=128;
    assert(!vfs_call(&c,&fs) && !c.gpr[3] && bytes[131]==3);
    for (unsigned sc=808;sc<=809;sc++) {
        c.gpr[11]=sc;c.gpr[3]=sc==808?4:3;c.gpr[4]=320;
        bytes[363]=0;
        assert(!vfs_call(&c,&fs) && !c.gpr[3] && bytes[363]==12 && bytes[370]==8);
        c.gpr[4]=464;
        assert(vfs_call(&c,&fs)==PPU_BAD_ADDRESS);
    }
    c.gpr[11]=802;c.gpr[3]=3;c.gpr[4]=256;c.gpr[5]=64;c.gpr[6]=144;
    assert(!vfs_call(&c,&fs) && !c.gpr[3] && bytes[151]==12 && !bytes[268]);
    c.gpr[11]=818;c.gpr[3]=3;c.gpr[4]=1;c.gpr[5]=2;
    assert(!vfs_call(&c,&fs) && c.gpr[3]==0x80010002u);
    c.gpr[3]=3;c.gpr[4]=(uint64_t)-4;
    assert(!vfs_call(&c,&fs) && !c.gpr[3] && bytes[151]==8);
    vfs_close(&fs);
}
int main(int argc,char **argv) {
    assert(argc==2 && catalog_scan(list,argv[1])==8);
    unsigned ran=0,blocked=0,large=0;
    for (unsigned i=0;i<8;i++) {
        Title *t=list+i;
        printf("%s %s %s\n",t->disc,t->path,t->diagnostic);
        if (!t->runnable) {
            if (strstr(t->disc,"/self.ISO")) assert(strstr(t->diagnostic,"SELF"));
            if (strstr(t->disc,"/self.ISO")) assert(strstr(t->boot_report,"header_status=truncated"));
            if (strstr(t->disc,"/visible.ISO")) {
                assert(strstr(t->boot_report,"elf_machine=21"));
                assert(strstr(t->boot_report,"load_segments=2"));
                assert(strstr(t->boot_report,"load_range_exceeds_limit=yes"));
            }
            if (strstr(t->disc,"/outside.ISO") || strstr(t->disc,"/overflow.ISO"))
                assert(strstr(t->boot_report,"header_status=invalid_program_table"));
            ++blocked;
            continue;
        }
        assert(t->image && !strcmp(t->id,"NX2DEMO01"));
        GuestReport r;
        assert(!guest_run_disc(t->path,t->disc,&r));
        assert(r.exited && r.exit_code==83 && r.opens==1 && r.bytes==4);
        check_reads(t);
        large+=t->volume_bytes>UINT32_MAX;
        ++ran;
    }
    assert(ran==2 && blocked==6 && large==1);
    puts("PASS: ISO catalog, PPC64 boot, high LBA, member bounds and unsupported formats");
}
