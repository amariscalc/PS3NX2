// SPDX-License-Identifier: MIT
// Controller Lab: buttons, pressure, sticks and motors, drawn with scissored clears. Hold Start and Select to end.
#include "gcm.h"
extern s32 cellPadGetInfo2(u32 *),cellPadSetPortSetting(u32,u32),cellPadSetActDirect(u32,void *);
static void box(s32 x,s32 y,s32 w,s32 h,u32 color) { if (x<0) x=0; if (y<0) y=0; put1(0x8c0,(u32)w<<16|(u32)x); put1(0x8c4,(u32)h<<16|(u32)y); put1(0x1d90,color); put1(0x1d94,0xf0); }
int main(void) {
    static const s16 place[16][2]={ // digital 1 then digital 2, bit 0 first
        {500,330},{470,500},{770,500},{740,330}, {260,240},{320,300},{260,360},{200,300}, {180,60},{1020,60},{180,110},{1020,110}, {980,240},{1040,300},{980,360},{920,300}};
    CHECK(graphics_start() && !cellPadInit(7));
    u32 seen=0,frames=0,ports=0; s32 low[4]={255,255,255,255},high[4]={0,0,0,0};
    for (u32 port=0;port<7;port++) cellPadSetPortSetting(port,2); // pressure
    for (;;frames++) {
        static u32 info[64]; CHECK(!cellPadGetInfo2(info)); ports=info[1];
        frame_begin(0xff0b1526);
        u32 end=0;
        for (u32 port=0;port<4;port++) {
            box(560+(s32)port*44,40,32,12,port<ports || (info[4+port]&1)?0xff6ae8ba:0xff26354a);
            PadData d; if (cellPadGetData(port,&d) || d.length<8) continue;
            u32 buttons=(u32)d.half[2]|(u32)d.half[3]<<8; seen|=buttons;
            if (port) continue;
            for (u32 i=0;i<16;i++) box(place[i][0],place[i][1],44,44,buttons>>i&1?0xff68e2ff:0xff1b2a40);
            for (u32 k=0;k<2;k++) { s32 x=d.half[6-2*k],y=d.half[7-2*k]; box(360+(s32)k*380,420,180,180,0xff16243a); box(360+(s32)k*380+x*160/255,420+y*160/255,20,20,0xffffce78); }
            for (u32 i=0;i<4;i++) { if (d.half[4+i]<low[i]) low[i]=d.half[4+i]; if (d.half[4+i]>high[i]) high[i]=d.half[4+i]; }
            for (u32 i=0;i<12 && d.length>=24;i++) box(330+(s32)i*52,680-d.half[8+i]*50/255,40,1+d.half[8+i]*50/255,0xff6ae8ba);
            u8 act[8]={(buttons&0x0800)!=0,(u8)(buttons&0x4000?255:buttons&0x2000?120:0)}; cellPadSetActDirect(port,act); // R1, Cross, Circle
            end=(buttons&9)==9;
        }
        put1(0x8c0,GW<<16); put1(0x8c4,GH<<16);
        show();
        if (end) break;
        CHECK(frames<1000000);
    }
    _sys_printf("PAD %d frames, buttons seen %04x, sticks %d-%d %d-%d %d-%d %d-%d",(int)frames,(int)seen,(int)low[0],(int)high[0],(int)low[1],(int)high[1],(int)low[2],(int)high[2],(int)low[3],(int)high[3]);
    return seen==0xffff && low[0]<10 && high[0]>245 && low[3]<10 && high[3]>245?42:7;
}
