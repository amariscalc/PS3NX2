// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
static uint16_t buttons(void *user) {
    return (*(unsigned*)user&1)?0x40:0;
}
static int present(void *user,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    unsigned *count=user;
    assert(w==160 && h==90 && pitch==640);
    assert(guest_rgba(p)==0xff902010u);
    assert(guest_rgba(p+89*pitch+636)==0xff907969u);
    assert(guest_rgba(p+43*pitch)==((*count&1)?0xff3078ffu:0xffdde824u));
    ++*count;
    return 1;
}
static int cancel(void *user,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)user; (void)p; (void)w; (void)h; (void)pitch;
    return 0;
}
int main(int argc,char **argv) {
    unsigned count=0;
    GuestIO io={.user=&count,.present=present,.buttons=buttons};
    GuestReport r;
    assert(argc==2);
    const char *err=guest_run_io(argv[1],NULL,&r,&io);
    fprintf(stderr,"Display: %s PC=%x op=%x frames=%u reads=%u exit=%u steps=%llu\n",
            err?err:ppu_status(r.status),r.pc,r.opcode,r.frames,r.polls,r.exit_code,(unsigned long long)r.steps);
    assert(!err && r.exited && r.exit_code==42 && r.imports==7);
    assert(count==240 && count==r.frames && count==r.polls);
    assert(r.methods==486 && r.clears==240 && r.last_method==0x1d94);
    io.present=cancel;
    assert(!guest_run_io(argv[1],NULL,&r,&io) && !r.exited && !r.frames && r.status==PPU_STOP);
    // Change the final method packet to request one word beyond current.
    FILE *commands=fopen(argv[1],"r+b");
    assert(commands && !fseek(commands,8192+420+1,SEEK_SET));
    assert(fputc(12,commands)!=EOF && !fclose(commands));
    assert(!guest_run_io(argv[1],NULL,&r,&io) && r.status==PPU_BAD_ADDRESS && !r.clears);
    commands=fopen(argv[1],"r+b");
    assert(commands && !fseek(commands,8192+420+1,SEEK_SET));
    assert(fputc(8,commands)!=EOF && fputc(0x1f,commands)!=EOF && !fclose(commands));
    assert(!guest_run_io(argv[1],NULL,&r,&io) && r.status==PPU_UNSUPPORTED && r.last_method==0x1f90);
    // Replace li r5,640 with a pitch shorter than the scanline.
    FILE *f=fopen(argv[1],"r+b");
    assert(f && !fseek(f,4096+4*19+2,SEEK_SET));
    assert(fputc(0,f)!=EOF && fputc(4,f)!=EOF && !fclose(f));
    assert(!guest_run_io(argv[1],NULL,&r,&io) && r.status==PPU_BAD_ADDRESS && !r.frames);
    puts("PASS: 486 RSX methods, 240 scissored clears, GCM scanout, pad, malformed packets and pitch");
}
