// SPDX-License-Identifier: MIT
// Audio Sync Lab: two ports mixed through ring buffers, clocked by notify events, against the video flip rate.
#include "gcm.h"
extern s32 cellAudioInit(void),cellAudioQuit(void),cellAudioPortOpen(void *,u32 *),cellAudioPortStart(u32),cellAudioPortStop(u32),cellAudioPortClose(u32),cellAudioGetPortConfig(u32,void *),cellAudioGetPortTimestamp(u32,u64,u64 *);
extern s32 cellAudioCreateNotifyEventQueue(u32 *,u64 *),cellAudioSetNotifyEventQueue(u64),cellAudioRemoveNotifyEventQueue(u64),cellAudioGetPortBlockTag(u32,u64,u64 *);
enum { BLOCKS=300 };
typedef struct { u32 index,status; u64 channels,blocks; u32 size,data; } Port;
int main(void) {
    struct { u64 channels,blocks,attribute; u32 level,pad; } ALIGN(8) stereo={2,8,0,0,0},surround={8,16,0x1000,0x3f000000,0}; Port a,b; u32 pa,pb,queue; u64 key,event[4];
    CHECK(graphics_start() && !cellAudioInit() && !cellAudioCreateNotifyEventQueue(&queue,&key) && !cellAudioSetNotifyEventQueue(key));
    CHECK(!cellAudioPortOpen(&stereo,&pa) && !cellAudioPortOpen(&surround,&pb) && !cellAudioGetPortConfig(pa,&a) && !cellAudioGetPortConfig(pb,&b) && !cellAudioPortStart(pa) && !cellAudioPortStart(pb));
    CHECK(a.size==2*4*256*8 && b.size==8*4*256*16 && a.status==1);
    u64 first=0,last=0,previous=0; static float wave[2048]; for (u32 i=0;i<2048;i++) wave[i]=sine((float)i*(6.2831853f/2048)); u32 blocks=0,frames=0; float p1=0,p2=0;
    u64 start=sys_time_get_system_time(),next=start;
    while (blocks<BLOCKS) {
        CHECK(!queue_receive(queue,event,1000000));
        u64 now=*(volatile u64*)(u64)a.index,other=*(volatile u64*)(u64)b.index,stamp;
        CHECK(!cellAudioGetPortTimestamp(pa,previous,&stamp));
        if (!blocks) first=sys_time_get_system_time();
        float *x=(float*)(u64)(a.data+(u32)((now+1)%8)*2048),*y=(float*)(u64)(b.data+(u32)((other+1)%16)*8192);
        for (u32 i=0;i<256;i++) { // 440 Hz and 660 Hz: a fifth, the second one only behind and to the sides
            p1+=440.f/48000; if (p1>=1) p1-=1; p2+=660.f/48000; if (p2>=1) p2-=1;
            x[2*i]=x[2*i+1]=.25f*wave[(u32)(s32)(p1*2048)&2047]; for (u32 k=0;k<8;k++) y[8*i+k]=k>=4?.3f*wave[(u32)(s32)(p2*2048)&2047]:0;
        }
        CHECK(!cellAudioGetPortBlockTag(pa,now,&previous)); ++blocks; last=sys_time_get_system_time();
        if (last>=next) { // video follows its own clock
            u32 bar=(blocks*1280u)/BLOCKS; frame_begin(0xff0b1526); put1(0x8c0,bar<<16|0); put1(0x8c4,80u<<16|320); put1(0x1d90,0xff68e2ff); put1(0x1d94,0xf0); put1(0x8c0,GW<<16); put1(0x8c4,GH<<16);
            show(); ++frames; next+=16667;
        }
    }
    u64 span=last-first,ideal=(u64)(BLOCKS-1)*16000/3; // 256 samples at 48 kHz
    CHECK(span+30000>ideal && span<ideal+60000 && frames>BLOCKS/8);
    CHECK(!cellAudioPortStop(pa) && !cellAudioPortStop(pb) && !cellAudioPortClose(pa) && !cellAudioPortClose(pb) && !cellAudioRemoveNotifyEventQueue(key) && !cellAudioQuit());
    _sys_printf("AUDIO %d blocks in %d us (ideal %d), %d frames alongside",BLOCKS,(int)span,(int)ideal,(int)frames);
    return 42;
}
