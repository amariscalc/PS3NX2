// SPDX-License-Identifier: MIT
// MultiSubsystem Game Demo: SPU physics, PPU threads, RSX rendering, ring buffer audio and the controller.
// Left stick moves the light sphere, Cross pushes the cubes, Circle changes the tempo, Start ends.
#include "gcm.h"
extern const u8 physics[];
extern s32 sys_spu_image_import(void *,const void *,u32);
extern s32 cellAudioInit(void),cellAudioQuit(void),cellAudioPortOpen(void *,u32 *),cellAudioPortStart(u32),cellAudioPortStop(u32),cellAudioPortClose(u32),cellAudioGetPortConfig(u32,void *);
extern s32 cellAudioCreateNotifyEventQueue(u32 *,u64 *),cellAudioSetNotifyEventQueue(u64),cellAudioRemoveNotifyEventQueue(u64),cellPadSetActDirect(u32,void *);
enum { CUBES=72, FLOOR=ASSETS+0x4000, SPHERE=ASSETS+0x5000 };
typedef struct { float p[4],v[4]; } Body;
static Body bodies[CUBES+1] ALIGN(128);
static volatile u32 stop,hits,tempo=1; static u32 blocks_played;
static u32 seed=7; static float rnd(void) { seed=seed*1664525u+1013904223u; return (float)(s32)(seed>>9)/8388608.f*.5f; }
static void audio_thread(u64 unused) {
    (void)unused;
    struct { u64 channels,blocks,attribute; u32 level,pad; } ALIGN(8) want={2,8,0,0,0}; struct { u32 index,status; u64 channels,blocks; u32 size,data; } ALIGN(8) got;
    u32 port=0,queue=0; u64 key=0,event[4];
    if (cellAudioInit() || cellAudioCreateNotifyEventQueue(&queue,&key) || cellAudioSetNotifyEventQueue(key) || cellAudioPortOpen(&want,&port) || cellAudioGetPortConfig(port,&got) || cellAudioPortStart(port)) sys_ppu_thread_exit(1);
    static const float scale[8]={220,261.63f,329.63f,392,440,392,329.63f,261.63f};
    float phase=0,bass=0,envelope=0,burst=0,crackle=0; u32 at=0,note=0,left=0,known=0; u64 index=*(volatile u64*)(u64)got.index;
    while (!stop) {
        if (queue_receive(queue,event,100000)) continue;
        u64 now=*(volatile u64*)(u64)got.index;
        index=(now+2)%got.blocks; // two blocks ahead of the reader
        float *out=(float*)(u64)(got.data+(u32)index*2048);
        if (hits!=known) { known=hits; burst=1; }
        for (u32 i=0;i<256;i++) {
            if (!left) { left=9600/tempo; note=(note+1)&7; envelope=1; }
            --left;
            phase+=scale[note]/48000; if (phase>=1) phase-=1;
            bass+=scale[note&4]*.25f/48000; if (bass>=1) bass-=1;
            crackle+=burst*(rnd()-.25f-crackle)*.35f;
            float t=phase<.5f?phase*4-1:3-phase*4,b=bass<.5f?bass*4-1:3-bass*4;
            float v=t*.16f*envelope+b*.18f+crackle*burst*2;
            out[2*i]=v*.9f; out[2*i+1]=v;
            envelope*=.99985f; burst*=.9996f;
        }
        ++blocks_played; ++at;
    }
    cellAudioPortStop(port); cellAudioPortClose(port); cellAudioRemoveNotifyEventQueue(key); lv2(129,queue,1,0,0,0,0); cellAudioQuit();
    sys_ppu_thread_exit(0);
}
static void geometry(void) {
    float *v=(float*)local(ASSETS);
    static const u8 corner[6]={0,1,2,0,2,3};
    for (u32 f=0;f<6;f++) for (u32 i=0;i<6;i++) { // counter-clockwise faces
        float a[3]={0,0,0},n[3]={0,0,0}; u32 axis=f/2; float side=f&1?-1.f:1.f; u32 c=f&1?corner[5-i]:corner[i];
        n[axis]=side; a[axis]=side; a[(axis+1)%3]=c==1||c==2?1.f:-1.f; a[(axis+2)%3]=c>=2?1.f:-1.f;
        for (u32 k=0;k<8;k++) *v++=k<3?a[k]:k==3?1:k<7?n[k-4]:0;
    }
    v=(float*)local(FLOOR);
    static const float q[4][2]={{-14,-14},{-14,14},{14,14},{14,-14}};
    for (u32 i=0;i<4;i++) { *v++=q[i][0]; *v++=0; *v++=q[i][1]; *v++=1; *v++=0; *v++=1; *v++=0; *v++=0; }
    v=(float*)local(SPHERE);
    for (u32 r=0;r<10;r++) for (u32 s=0;s<=20;s++) for (u32 k=0;k<2;k++) {
        float a=(float)(r+k)*3.1415927f/10,b=(float)(s%20)*6.2831853f/20,x=sine(a)*cosine(b),y=cosine(a),z=sine(a)*sine(b);
        *v++=x; *v++=y; *v++=z; *v++=1; *v++=x; *v++=y; *v++=z; *v++=0;
    }
}
static void programs(void) {
    // Lit color, fading into the background with distance (TEX1.x)
    fp_begin(SHADERS); fp(FMOV,1,1,5,0,1u<<31,FI,0,0); fp(FLRP,0,7,1,0,0,SW(FT(1),0),FC,FI); fp_const(.043f,.075f,.15f,1); fp(FMOV,0,8,0,0,1,FC,0,0); fp_const(1,1,1,1);
    // Floor: tiles from the world position, light falls off around the sphere in constant space (TEX2 = position - light)
    fp_begin(SHADERS+0x400); fp(FMUL,1,5,4,0,0,FI,FC,0); fp_const(.25f,0,.25f,0); fp(FFRC,1,5,0,0,0,FT(1),0,0); fp(FSLT,1,5,0,0,0,FT(1),SW(FC,0),0); fp_const(.5f,0,0,0);
        fp(FADD,1,2,0,0,0,SW(FT(1),0),SW(NEG(FT(1)),ZZZZ),0); fp(FMUL,1,2,0,0,0,FT(1),FT(1),0); // exclusive or
        fp(FDP3,2,1,6,0,0,FI,FI,0); fp(FMAD,2,1,0,0,0,SW(FT(2),0),SW(FC,0),SW(FC,YYYY)); fp_const(.25f,.35f,0,0); fp(FRCP,2,1,0,0,0,SW(FT(2),0),0,0);
        fp(FMAD,0,7,0,0,0,SW(FT(1),YYYY),SW(FC,0),SW(FC,YYYY)); fp_const(.10f,.09f,0,0); fp(FMAD,0,7,0,0,0,SW(FT(2),0),FC,FT(0)); fp_const(.10f,.22f,.30f,0);
        fp(FMOV,1,1,5,0,1u<<31,FI,0,0); fp(FLRP,0,7,0,0,0,SW(FT(1),0),FC,FT(0)); fp_const(.043f,.075f,.15f,1); fp(FMOV,0,8,0,0,1,FC,0,0); fp_const(1,1,1,1);
}
static void world_program(void) { // c0-3 view projection, c4 scale, c5 position, c6 color, c7 light position, c8 terms
    vp_begin();
    vp(VMOV,2,31,15,0,5,VC,0,0,0);
    vp(VMAD,0,31,15,0,4,VI,VC,VT(2),0);
    for (u32 i=0;i<4;i++) vp(VDP4,1,31,8>>i,0,i,VT(0),VC,0,0);
    vp(VMOV,63,0,15,0,0,VT(1),0,0,0);
    vp(VADD,3,31,15,0,7,VT(0)|1u<<16,0,VC,0);                     // light - position
    vp(VDP3,4,31,8,0,0,VT(3),VT(3),0,0);
    vp(VDP3,5,31,8,1,0,VI,VT(3),0,0);                              // n . l
    vp(VMOV,6,31,15,0,8,VC,0,0,0);
    vp(10,5,31,8,0,0,VT(5),XXXX<<8|6<<2|1,0,0);                    // at least the ambient term
    vp(VMUL,5,31,8,0,0,XXXX<<8|5<<2|1,YYYY<<8|6<<2|1,0,0);
    vp(VMAD,5,31,8,0,8,ZZZZ<<8|3,XXXX<<8|5<<2|1,WWWW<<8|6<<2|1,0);
    vp(VMUL,63,1,15,0,6,XXXX<<8|5<<2|1,VC,0,0);
    vp(VMOV,63,7,15,0,0,VT(0),0,0,0);
    vp(VMOV,63,9,15,0,0,VT(3),0,0,0);
    vp(VMUL,1,31,1,0,9,VT(1),VC,0,0);                              // distance / range
    vp(VMOV,63,8,15,0,0,WWWW<<8|1<<2|1,0,0,1);
    vp_end(3,1|1<<14|1<<15|1<<16);
}
static void object(float x,float y,float z,float s,float r,float g,float b) { float c[12]={s,s,s,1,x,y,z,0,r,g,b,1}; constants(4,c,3); }
int main(void) {
    CHECK(graphics_start() && !cellPadInit(7));
    geometry(); programs();
    for (u32 i=0;i<CUBES;i++) { Body *b=bodies+i; b->p[0]=rnd()*18-4.5f; b->p[1]=2+rnd()*14; b->p[2]=rnd()*18-4.5f; b->p[3]=0; for (u32 k=0;k<3;k++) b->v[k]=rnd()*8-2; b->v[3]=0; }
    // SPU thread
    static struct { u32 type,entry,segments,count; } image; static const char name[]="Physics";
    struct { u32 size,name,type,container; } ga={sizeof name,EA(name),0,0}; struct { u32 name,length,option; } ta={EA(name),sizeof name,0}; u64 args[4]={EA(bodies),CUBES,0,0}; u32 group,spu;
    CHECK(!sys_spu_image_import(&image,physics,1) && !lv2(170,(u64)&group,1,100,(u64)&ga,0,0) && !lv2(172,(u64)&spu,group,0,(u64)&image,(u64)&ta,(u64)args) && !lv2(173,group,0,0,0,0,0));
    static u32 entry[2] ALIGN(8); u64 audio; descriptor(entry,(const void*)audio_thread);
    CHECK(!sys_ppu_thread_create(&audio,entry,0,500,16384,1,"audio"));
    float px=0,pz=2,angle=0; u32 frame=0,held=0,rumble=0; volatile u32 *done=(volatile u32*)&bodies[CUBES];
    for (;;frame++) {
        static PadData pad;
        s32 connected=!cellPadGetData(0,&pad) && pad.length>0;
        u32 buttons=connected?(u32)pad.half[2]<<8|pad.half[3]:0,pressed=buttons&~held; held=buttons;
        float sx=0,sz=0;
        if (connected) { sx=((float)pad.half[6]-128)/128; sz=((float)pad.half[7]-128)/128; if (sx*sx<.01f) sx=0; if (sz*sz<.01f) sz=0; if (buttons&0x8000) sx=-1; if (buttons&0x2000) sx=1; if (buttons&0x1000) sz=-1; if (buttons&0x4000) sz=1; }
        else { sx=sine((float)frame*.05f)*.6f; sz=cosine((float)frame*.04f)*.6f; if (frame%80==40) pressed|=0x40; } // plays by itself
        if (pressed&0x0800 || (!connected && frame==240)) break;
        px+=sx*.12f; pz+=sz*.12f; if (px>5) px=5; if (px<-5) px=-5; if (pz>5) pz=5; if (pz<-5) pz=-5;
        if (pressed&0x20) tempo=tempo%3+1;
        if (pressed&0x40) {
            for (u32 i=0;i<CUBES;i++) { Body *b=bodies+i; float x=b->p[0]-px,z=b->p[2]-pz,d=x*x+z*z+.3f; if (d<12) { b->v[0]+=x*9/d; b->v[2]+=z*9/d; b->v[1]+=7/d+2; } }
            ++hits; rumble=12;
        }
        if (connected && (rumble==12 || rumble==1)) { u8 act[8]={rumble==12,rumble==12?200:0}; cellPadSetActDirect(0,act); }
        if (rumble) --rumble;
        CHECK(!lv2(184,spu,0,1,0,0,0));                             // one physics step on the SPU while the PPU builds commands
        frame_begin(0xff0b1326);
        float view[16],proj[16],m[16];
        angle+=.004f; float s=.35f,c=.9367f,ca=cosine(angle),sa=sine(angle);
        float yaw[16]={ca,0,sa,0, 0,1,0,0, -sa,0,ca,0, 0,0,0,1},pitch[16]={1,0,0,0, 0,c,-s,-2.2f, 0,s,c,-15, 0,0,0,1};
        multiply(view,pitch,yaw); perspective(proj,1.7f,16.f/9,.5f,60); multiply(m,proj,view); constants(0,m,4);
        { float k[12]={px,1.2f,pz,0, .0f,.16f,1.05f,.20f, .034f,.034f,.034f,.034f}; constants(7,k,3); }
        put1(0xa74,1); put1(0xa70,1); put1(0xa6c,0x201); put1(0x183c,1); put1(0x1830,0x405); put1(0x1834,0x901);
        world_program();
        attribute(0,FLOOR,32,4); attribute(1,FLOOR+16,32,4); fp_use(SHADERS+0x400,0x40); object(0,0,0,1,1,1,1); draw(8,0,4);
        attribute(0,ASSETS,32,4); attribute(1,ASSETS+16,32,4); fp_use(SHADERS,0x40);
        for (u32 i=0;i<100000 && *done<=frame;i++) if (i<2000) __asm__ volatile("or 27,27,27"); else lv2(141,20,0,0,0,0,0); // physics result of this frame
        CHECK(*done==frame+1);
        for (u32 i=0;i<CUBES;i++) { const Body *b=bodies+i; float h=(float)(i%12)/12; object(b->p[0],b->p[1],b->p[2],.33f,.35f+.6f*h,.75f-.35f*h,.95f-.6f*(float)(i%5)/5); draw(5,0,36); }
        put1(0x183c,0);
        attribute(0,SPHERE,32,4); attribute(1,SPHERE+16,32,4); object(px,1.2f,pz,.4f,6,5.4f,4); for (u32 r=0;r<10;r++) draw(6,r*42,42);
        show();
    }
    stop=1; u64 v; u32 cause,status;
    CHECK(!lv2(44,audio,(u64)&v,0,0,0,0) && !v && !lv2(184,spu,0,0,0,0,0) && !lv2(178,group,(u64)&cause,(u64)&status,0,0,0) && cause==2);
    _sys_printf("DEMO %d frames, SPU physics %d steps, %d cubes, %d audio blocks, %d pulses",(int)frame,(int)*done,CUBES,(int)blocks_played,(int)hits);
    return 42;
}
