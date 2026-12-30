// SPDX-License-Identifier: MIT
// AUDIOVIDEO: a metronome. Every half second of sound a click and a flash belong together; the distance between the
// audio clock and the picture is measured for the whole run. Plays 5.1 content through an eight channel port.
#include "tiles.h"
extern s32 cellAudioInit(void),cellAudioQuit(void),cellAudioPortOpen(void *,u32 *),cellAudioPortStart(u32),cellAudioPortStop(u32),cellAudioPortClose(u32),cellAudioGetPortConfig(u32,void *),cellAudioCreateNotifyEventQueue(u32 *,u64 *),cellAudioSetNotifyEventQueue(u64),cellAudioRemoveNotifyEventQueue(u64),cellAudioGetPortBlockTag(u32,u64,u64 *);
static volatile u32 blocks,passed,stop,ready; static volatile u64 began; static struct { u32 index,status; u64 channels,blocks; u32 size,data; } port_info ALIGN(8);
static void music(u64 unused) {
    (void)unused; struct { u64 channels,blocks,attribute; u32 level,pad; } ALIGN(8) want={8,8,0,0,0}; u32 port=0,queue=0; u64 key=0,event[4],n=0,tag,first=0; float p=0,q=0;
    if (cellAudioInit() || cellAudioCreateNotifyEventQueue(&queue,&key) || cellAudioSetNotifyEventQueue(key) || cellAudioPortOpen(&want,&port) || cellAudioGetPortConfig(port,&port_info) || cellAudioPortStart(port)) sys_ppu_thread_exit(1);
    while (!stop) {
        if (queue_receive(queue,event,100000)) continue;
        u64 now=*(volatile u64*)(u64)port_info.index; cellAudioGetPortBlockTag(port,now,&tag);
        if (!blocks) { began=sys_time_get_system_time(); first=tag; }
        passed=(u32)(tag-first)+1; n=(tag-first)*256; float *o=(float*)(u64)(port_info.data+(u32)((now+1)%8)*8192);
        for (u32 i=0;i<256;i++,n++) {
            u32 beat=(u32)(n%24000); float click=beat<1200?(float)(1200-beat)/1200:0; // 25 ms
            p+=1000.f/48000; if (p>=1) p-=1; q+=110.f/48000; if (q>=1) q-=1; float tick=sine(p*6.2831853f)*click*.5f,bed=(q<.5f?q*4-1:3-q*4)*.08f;
            float *s=o+8*i; s[0]=s[1]=bed; s[2]=tick; s[3]=bed*.5f; s[4]=s[5]=bed*.5f; s[6]=s[7]=0;
        }
        ++blocks; ready=1;
    }
    cellAudioPortStop(port); cellAudioPortClose(port); cellAudioRemoveNotifyEventQueue(key); lv2(129,queue,1,0,0,0,0); cellAudioQuit(); sys_ppu_thread_exit(0);
}
int main(void) {
    static u32 opd[2]; u64 id,v; descriptor(opd,(void*)music);
    CHECK(graphics_start()); tiles_start(); fp_begin(SHADERS); fp(FMOV,0,15,1,0,1,FI,0,0);
    CHECK(!sys_ppu_thread_create(&id,opd,0,500,16384,1,"music")); while (!ready) lv2(141,1000,0,0,0,0,0);
    s32 least=1<<30,most=-(1<<30); u32 frames=0; u64 start=sys_time_get_system_time();
    for (;frames<240;frames++) {
        u64 us=sys_time_get_system_time()-began; u32 heard=passed; float phase=(float)(us%500000)/500000; // where the picture is
        frame_begin(phase<.05f?0xff5a7ea8:0xff0b1326); tiles_program(); fp_use(SHADERS,0x40); attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4);
        { float e[16]={0,0,0,0, 0,0,0,1, .41f,.89f,1,1, 0,0,0,0}; tile(140+1000*phase,300,16,120,e); e[8]=1; e[9]=.7f; e[10]=.33f; float beat=(float)(heard*256%24000)/24000; tile(140+1000*beat,440,16,60,e); }
        show();
        s32 distance=(s32)((s64)us-(s64)heard*16000/3); if (frames>10) { if (distance<least) least=distance; if (distance>most) most=distance; }
    }
    u32 took=(u32)(sys_time_get_system_time()-start); stop=1; CHECK(!lv2(44,id,(u64)&v,0,0,0,0) && !v);
    if (most-least>=100000) _sys_printf("distance %d..%d us\n",(int)least,(int)most);
    CHECK(most-least<100000); // lip sync is lost near 45 ms, a serial run on a slow host may exceed that
    _sys_printf("AUDIOVIDEO %d frames in %d ms, sound within %d..%d us of the picture, %d of %d blocks of 8 channels",(int)frames,(int)(took/1000),(int)least,(int)most,(int)blocks,(int)passed);
    return 42;
}
