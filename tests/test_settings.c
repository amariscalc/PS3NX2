// SPDX-License-Identifier: MIT
#include "report.h"
#include "settings.h"
#include "scale.h"
#include "pace.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IOLBF,0);
    const char *dir=argc>1?argv[1]:"/tmp";
    char path[256],text[512];
    Settings a,b;
    settings_defaults(&a);
    assert(settings_number(&a,SET_RESOLUTION)==100 && settings_number(&a,SET_VOLUME)==100);
    settings_step(&a,SET_PROFILE,1); assert(a.value[SET_PROFILE]==2 && settings_number(&a,SET_RESOLUTION)==75 && settings_number(&a,SET_DYNAMIC)==60);
    settings_step(&a,SET_PROFILE,-2); assert(!a.value[SET_PROFILE] && !settings_workers(&a,8)); settings_step(&a,SET_PROFILE,1); assert(settings_workers(&a,8)==6 && settings_workers(&a,4)==2 && settings_workers(&a,1)==1);
    settings_step(&a,SET_VOLUME,1); assert(a.value[SET_PROFILE]==1); settings_step(&a,SET_VOLUME,-1);
    settings_step(&a,SET_RESOLUTION,1); assert(a.value[SET_PROFILE]==4 && settings_number(&a,SET_RESOLUTION)==125);
    for (unsigned i=0;i<SET_COUNT;i++) { Settings c=a; settings_step(&c,i,(int)setting_info[i].count); for (unsigned k=0;k<SET_COUNT;k++) assert(i==SET_PROFILE || k==SET_PROFILE || c.value[k]==a.value[k]); assert(settings_name(&c,i)); }
    a.map[3]=1;
    snprintf(path,sizeof path,"%s/settings.ini",dir);
    settings_defaults(&b);
    assert(settings_save(&a,&b,path)); // only the differences
    Settings c=b; settings_step(&c,SET_VOLUME,-2);
    assert(settings_load(&c,path) && c.map[3]==1 && c.value[SET_PROFILE]==4 && settings_number(&c,SET_VOLUME)==50);
    FILE *f=fopen(path,"w"); fputs("volume=99\nnonsense\nbutton44=1\nppu=x\nspu=1\n",f); fclose(f);
    settings_defaults(&c); assert(settings_load(&c,path) && c.value[SET_VOLUME]==4 && c.value[SET_SPU]==1);
    settings_text(&c,text,sizeof text); assert(strstr(text,"spu=1 "));
    remove(path); assert(!settings_load(&c,path));
    // Report as JSON of a real run, checked by the script that follows
    static GuestReport r;
    GuestIO io={.unbounded=1,.budget=100000000,.ppu_interpreter=1};
    const char *error=argc>2?guest_run_io(argv[2],NULL,&r,&io):"no \"title\"\n";
    snprintf(path,sizeof path,"%s/report.json",dir);
    f=fopen(path,"w"); assert(f);
    ReportContext x={"test","0000","Títle \"x\"","ID","boot","none"};
    report_json(f,&r,error,&x); fclose(f);
    if (argc>2) printf("  %s: %s, stage %d, %llu translated\n",argv[2],report_outcome(&r,error),report_stage(&r,error),(unsigned long long)r.native_steps);
    assert(argc<3 || (!r.native_steps && report_stage(&r,error)>=REPORT_LOADS));
    // Scaling: same size is a copy, constants stay constant, a ramp stays monotonic and centered
    static uint8_t in[64*36*4],out[1920*1080*4];
    for (unsigned y=0;y<36;y++) for (unsigned x=0;x<64;x++) { uint8_t *q=in+4*(y*64+x); q[0]=9; q[1]=(uint8_t)(x*4); q[2]=(uint8_t)(y*7); q[3]=77; }
    scale_image(out,256,64,36,in,256,64,36,1,1);
    for (unsigned i=0;i<64*36;i++) assert(out[4*i]==in[4*i+1] && out[4*i+1]==in[4*i+2] && out[4*i+2]==77 && out[4*i+3]==255);
    for (unsigned mode=0;mode<2;mode++) {
        scale_image(out,7680,1920,1080,in,256,64,36,1,(int)mode);
        for (unsigned y=0;y<1080;y+=13) for (unsigned x=1;x<1920;x++) { const uint8_t *q=out+7680*y+4*x; assert(q[0]>=q[-4] && q[2]==77 && q[3]==255 && (!mode || q[0]-q[-4]<=1)); }
        assert(out[0]==0 && out[4*1919]==252 && out[7680*1079+1]==245);
    }
    scale_image(out,64*2,32,18,in,256,64,36,1,1); assert(out[0]>=1 && out[0]<=3);
    // Dynamic resolution: a title whose cost is part fixed and part pixels, with noise and two heavy scenes
    Pace p; pace_start(&p,1000./60,50,100);
    unsigned late=0,seed=7,settled=0;
    for (unsigned i=0;i<3600;i++) {
        double heavy=i>600 && i<1500?2.2:i>2400 && i<2700?1.6:1,k=pace_percent(&p)/100.;
        seed=seed*1103515245+12345;
        double ms=4+8.5*heavy*k*k+(double)(seed>>16&255)/255;
        late+=ms>1000./60;
        pace_frame(&p,ms);
        if (i==1499) settled=pace_percent(&p);
    }
    printf("  dynamic resolution: %u%% in the heavy scene, %u%% at the end, %u of 3600 frames late, %u changes\n",settled,pace_percent(&p),late,p.changes);
    assert(settled<100 && settled>=67 && pace_percent(&p)==100 && late<150 && p.changes<24);
    Pace steady; pace_start(&steady,1000./30,50,150); // the edge of the budget must not make it oscillate
    for (unsigned i=0;i<6000;i++) pace_frame(&steady,20+9*pace_percent(&steady)/100.*pace_percent(&steady)/100.);
    assert(steady.changes<=8);
    puts("PASS: settings files, profiles, per-title differences, output scaling and JSON report");
}
