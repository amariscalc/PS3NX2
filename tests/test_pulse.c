// SPDX-License-Identifier: MIT
#include "guest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct { unsigned frame,blocks,hits,mode; } Player;
static const unsigned lanes[]={0,2,1,2,0,1,0,2,2,1};
static unsigned lane(Player *p) {
    unsigned target=lanes[p->frame/60];
    return p->mode==2?(target+1)%3:target;
}
static uint16_t buttons(void *user) {
    Player *p=user;
    return p->mode==1?0:lane(p)==0?0x8000:lane(p)==2?0x2000:0;
}
static uint32_t sticks(void *user) {
    Player *p=user;
    return 0x80800080u|((p->mode==1?lane(p):1)*120u<<8);
}
static int sound(void *user,const int16_t *pcm) {
    Player *p=user;
    assert(p->frame%60==55 && p->mode!=2 && pcm[2]==pcm[3]);
    if (!(p->blocks%8)) assert(pcm[2]>500);
    ++p->blocks;
    return 1;
}
static int draw(void *user,const uint8_t *pixels,unsigned w,unsigned h,unsigned pitch) {
    Player *p=user;
    assert(w==256 && h==144 && pitch==1024 && p->frame<600);
    if (p->frame%60==55 && p->mode!=2) ++p->hits;
    for (unsigned x=0;x<w;x++) {
        unsigned left=24+80*lane(p);
        assert((guest_rgba(pixels+126*pitch+x*4)==0xffd3ea37u)==(x>=left && x<left+48));
        assert((guest_rgba(pixels+7*pitch+x*4)==0xff4db4ffu)==(x>=18 && x<18+22*p->hits));
    }
    ++p->frame;
    return 1;
}
int main(int argc,char **argv) {
    assert(argc==2 || argc==3);
    for (unsigned i=0;i<3;i++) {
        Player p={.mode=i};
        GuestIO io={.user=&p,.present=draw,.buttons=buttons,.audio=sound,.sticks=sticks};
        GuestReport r;
        const char *err=guest_run_io(argv[1],NULL,&r,&io);
        fprintf(stderr,"Pulse %u %s pc=%x op=%x sc=%llu frames=%u hits=%u blocks=%u exit=%u\n",
            i,err?err:ppu_status(r.status),r.pc,r.opcode,(unsigned long long)r.syscall_id,
            r.frames,p.hits,p.blocks,r.exit_code);
        assert(!err && r.exited && r.exit_code==42 && r.imports==15);
        assert(r.image_size==(argc==3?260u:31u)*1024*1024);
        // Sparse mapping: the image, stacks, video memory and services, not the 260 MiB span.
        assert(r.arena_size<100u*1024*1024);
        assert(r.tls_size==(argc==3?276u:0u));
        assert(!strcmp(r.tty,i==2?"PULSE   00 / 10 ":"PULSE   10 / 10 "));
        assert(r.frames==600 && r.polls==600 && r.triangles==7200 && r.texels);
        // Same totals as the alpha.14 interpreter. WIDE adds a 27 instruction memory check.
        assert(r.steps==(i==2?148356u:149756u)+(argc==3?27u:0u) && r.block_hits>r.blocks);
        if (!i) printf("steps=%llu blocks=%llu native=%u inlined=%u called=%u committed=%u MiB\n",(unsigned long long)r.steps,
            (unsigned long long)r.blocks,r.jit_blocks,r.jit_inlined,r.jit_called,r.arena_size>>20);
#ifdef __aarch64__
        assert(!r.jit_failure && r.jit_blocks);
#endif
        assert(r.audio_blocks==p.blocks && p.blocks==(i==2?0u:80u));
    }
}
