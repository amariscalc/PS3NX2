#define _POSIX_C_SOURCE 200809L
// SPDX-License-Identifier: MIT
#include <switch.h>
#include <switch/services/audout.h>
#include <stdio.h>
#include <dirent.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>
#include "ppu.h"
#include "guest.h"
#include "report.h"
#include "elf64.h"
#include "loader.h"
#include "platform.h"
#include "platform_probe.h"
#ifdef PS3NX2_RPCS3
#include "rpcs3_ppu.h"
#endif
#ifdef PS3NX2_DRAKO3D
#include "drako_transfer.h"
#include <drako3d.h>
#include <errno.h>

#define LOG_PATH "sdmc:/PS3NX2-gpu.log"
#define REQUEST "sdmc:/PS3NX2-copy.once"
#define STATUS "sdmc:/PS3NX2-copy.txt"
static int log_error;

void ps3_trace(const char *step, unsigned rc) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) { log_error = errno; return; }
    if (fprintf(f, "%s 0x%08X\n", step, rc) < 0) log_error = EIO;
    if (fclose(f)) log_error = EIO;
}

static int save_line(const char *path, const char *line) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    int ok = fprintf(f, "%s\n", line) >= 0;
    return fclose(f) == 0 && ok;
}

// Consume before starting GPU work so a crash cannot cause a startup loop.
static int consume_request(void) {
    FILE *f = fopen(REQUEST, "r");
    if (!f) return 0;
    char line[32];
    if (!fgets(line, sizeof line, f)) { fclose(f); return 0; }
    int valid = !strcmp(line, PS3NX2_VERSION "\n");
    if (!valid && !strcmp(line, PS3NX2_VERSION " display\n")) valid = 2;
    fclose(f);
    if (!valid) return 0;
    if (remove(REQUEST)) {
        ps3_trace("Cannot clear GPU request", errno);
        return 0;
    }
    return valid;
}

static int run_copy(void) {
    ps3_trace("BEGIN isolated 64 KiB copy", 0);
    if (!save_line(STATUS, PS3NX2_VERSION " incomplete") || log_error) {
        ps3_trace("Copy cancelled: SD error", 1);
        return 1;
    }
    int ok = drako_transfer_selftest();
    ps3_trace(ok ? "Copy PASS" : "Copy FAIL", ok ? 0 : 1);
    if (!save_line(STATUS, ok ? PS3NX2_VERSION " PASS" : PS3NX2_VERSION " FAIL"))
        ps3_trace("Status write failed", 1);
    ps3_trace("Leaving isolated test", 0);
    return 0;
}

#endif
#ifdef PS3NX2_UAM2
#include "uam2_shader.h"
#endif
#ifndef PS3NX2_COMMIT
#define PS3NX2_COMMIT "unknown"
#endif
#define ROOT "sdmc:/switch/PS3NX2/"
#include "aurora.h"
#include "compat.h"
#include "gpu.h"
#include "scale.h"
#include "platform.h"
#include "host_lock.h"
#include <sys/stat.h>
#include <time.h>
static Aurora ui;
static void activity(const char *msg) {
    memset(ui.result,0,sizeof ui.result);
    snprintf(ui.result[0],sizeof ui.result[0],"%s",msg);
}

// ---- Files that belong to a title: own settings and how far its last run got
static void title_file(const Title *t,const char *folder,const char *end,char out[192]) {
    char key[64];
    title_key(t,key);
    snprintf(out,192,ROOT "%s/%s%s",folder,key,end);
}
static void load_own(const Title *t) { char path[192]; title_file(t,"config",".ini",path); ui.own=ui.global; settings_load(&ui.own,path); }
static void save_settings(void) {
    if (!ui.editing) { if (!settings_save(&ui.global,NULL,ROOT "config.ini")) activity("No se pudieron guardar los ajustes"); return; }
    char path[192];
    mkdir(ROOT "config",0777);
    title_file(ui.titles+ui.editing-1,"config",".ini",path);
    if (!memcmp(&ui.own,&ui.global,sizeof ui.own)) { remove(path); return; }
    if (!settings_save(&ui.own,&ui.global,path)) activity("No se pudieron guardar los ajustes");
}
static void inspect(void) { // saves of the selected title
    int i=aurora_selected(&ui);
    ui.save_folders=0; ui.save_bytes=0;
    if (i>=0) ui.save_bytes=title_saves(ROOT,ui.titles+i,&ui.save_folders);
}
static void scan_files(void) {
    ui.count=catalog_scan(ui.titles,ROOT);
    memset(ui.item,0,2*sizeof *ui.item);
    for (unsigned i=0;i<ui.count;i++) record_load(ui.record+i,ROOT,ui.titles+i);
    unsigned at[CATALOG_MAX];
    if (ui.tab==TAB_GAMES && !aurora_titles(&ui,TAB_GAMES,at)) ui.tab=TAB_DEMOS;
    inspect();
}
static void save_stage(unsigned index,ReportStage stage,const char *why,uint64_t seconds) {
    record_run(ui.record+index,stage,why,platform_wall_time().seconds,seconds);
    if (!record_save(ui.record+index,ROOT,ui.titles+index)) activity("No se pudo guardar el estado del título");
}

// ---- Output while a title runs
#include "audio_sink.h"
#include "audio_out.inc"
static Settings active;             // settings of the running title
static GuestReport report;
static Framebuffer fb;
static int width=AURORA_W,height=AURORA_H,application_ended;
static double seconds(void) { struct timespec t={0}; clock_gettime(CLOCK_MONOTONIC,&t); return (double)t.tv_sec+(double)t.tv_nsec/1e9; }
static struct { double at,frame; uint64_t ppu,native,spu,spu_native,draws; unsigned frames; char text[8][96]; unsigned lines,serial; double worst; } live;
static void sample(double fps,double ms,double worst,double span) { // twice a second for the graphs
    static uint64_t steps,spu,busy;
    const GuestReport *r=&report;
    if (!ui.perf.count) steps=spu=busy=0;
    uint64_t rsx=r->rsx_busy_us;
    PerfSample p={.fps=(float)fps,.ms=(float)ms,.worst=(float)worst,.busy=(float)r->frame_busy_ms,.ppu=(float)((double)(r->steps-steps)/1e6/span),.spu=(float)((double)(r->spu.steps-spu)/1e6/span),
        .rsx=(float)((double)(rsx-busy)/1e4/span),.memory=(float)r->arena_size/1048576.f,.scale=(float)r->scale_now};
    steps=r->steps; spu=r->spu.steps; busy=rsx;
    perf_add(&ui.perf,&p);
}
static void measure(void) { // rates over the last second
    double now=seconds(),gap=now-live.frame;
    live.frame=now;
    if (gap>live.worst) live.worst=gap;
    ++live.frames;
    double span=now-live.at;
    if (span<.5) return;
    sample(live.frames/span,1000*span/live.frames,1000*live.worst,span);
    ++live.serial;
    const GuestReport *r=&report;
    double steps=(double)(r->steps-live.ppu),spu=(double)(r->spu.steps-live.spu);
    unsigned n=0;
    snprintf(live.text[n++],96,"%.1f FPS   %.1f ms   máx. %.1f ms",live.frames/span,1000*span/live.frames,1000*live.worst);
    if (active.value[SET_OVERLAY]>1) {
        snprintf(live.text[n++],96,"PPU %.1f MIPS   %.0f %% ARM64   %u bloques",steps/1e6/span,steps>0?100*(double)(r->native_steps-live.native)/steps:0,r->jit_blocks);
        snprintf(live.text[n++],96,"SPU %.1f MIPS   %.0f %% ARM64   %u grupos",spu/1e6/span,spu>0?100*(double)(r->spu.native_steps-live.spu_native)/spu:0,r->spu_groups_running);
        snprintf(live.text[n++],96,"%s   %.1f dibujos por fotograma   RSX %.1f ms",r->graphics?r->graphics:"",(double)(r->rsx.draws-live.draws)/live.frames,r->frame_busy_ms);
        if (r->gpu_stats) { const GpuStats *g=r->gpu_stats; snprintf(live.text[n++],96,"Shaders %u   por software %llu   directos %llu   resolución %u %%",(unsigned)g->compiled,(unsigned long long)g->fallbacks,(unsigned long long)g->direct_frames,r->scale_now); }
        snprintf(live.text[n++],96,"%u MiB   máximo %llu MiB",r->arena_size>>20,(unsigned long long)(r->peak_bytes>>20));
        snprintf(live.text[n++],96,"Audio %u bloques en cola   %u perdidos   ritmo %.4f",(unsigned)__builtin_popcount(pending),r->audio_underruns,sink.rate);
        if (n<8) snprintf(live.text[n++],96,"Hilos: %u SPU%s%s   regiones PPU %u",r->spu_workers,r->rsx_thread?", RSX":"",r->audio_thread?", audio":"",r->jit_regions);
    }
    live.lines=n;
    live.at=now; live.ppu=r->steps; live.native=r->native_steps; live.spu=r->spu.steps; live.spu_native=r->spu.native_steps; live.draws=r->rsx.draws; live.frames=0; live.worst=0;
}
static PadState pads[4];
static double leaving;
static HidVibrationDeviceHandle vibration[4][2][2];
static int rumbling;
static int keep_running(void) { // minus and plus held together return to Aurora
    if (!appletMainLoop()) { application_ended=1; return 0; }
    u64 all=0;
    for (unsigned i=0;i<4;i++) { padUpdate(pads+i); all|=padGetButtons(pads+i); }
    if ((all&(HidNpadButton_Plus|HidNpadButton_Minus))!=(HidNpadButton_Plus|HidNpadButton_Minus)) { leaving=0; return 1; }
    if (leaving==0) leaving=seconds();
    return seconds()-leaving<.8;
}
static HostLock screen_lock;             // the framebuffer: dialogs and frames come from different threads
static char question[2][256];            // text of an open dialog, drawn over direct frames
static unsigned presenter(void) { return active.value[SET_THREADS]?2:1; }
static int show_pixels(const uint8_t *pixels,unsigned w,unsigned h,unsigned pitch,int guest) {
    if (!active.value[SET_THREADS] && !keep_running()) return 0; // with threads the emulation thread polls
    measure();
    u32 stride=0;
    host_lock(&screen_lock,presenter());
    uint8_t *dst=framebufferBegin(&fb,&stride);
    if (!dst || stride<(u32)width*4) { if (dst) framebufferEnd(&fb); host_unlock(&screen_lock); return 0; }
    unsigned filter=active.value[SET_FILTER];
    if (filter<2 || !upscale_image(dst,stride,(unsigned)width,(unsigned)height,pixels,pitch,w,h,guest,settings_number(&active,SET_SHARPNESS)))
        scale_image(dst,stride,(unsigned)width,(unsigned)height,pixels,pitch,w,h,guest,filter>0);
    if (active.value[SET_OVERLAY] && live.lines && width==AURORA_W && stride==AURORA_W*4) {
        const char *lines[8]; int size[2];
        for (unsigned i=0;i<live.lines;i++) lines[i]=live.text[i];
        aurora_performance((uint32_t*)(void*)dst,lines,live.lines,active.value[SET_OVERLAY]>1?&ui.perf:NULL,size);
    }
    framebufferEnd(&fb);
    host_unlock(&screen_lock);
    return 1;
}
// Direct presentation: the GPU device shows its own image. Only the panel is prepared here.
static const GpuPresent *next_frame(void *unused,unsigned w,unsigned h) {
    (void)unused;
    static uint32_t *canvas,*panel; static unsigned drawn; static int size[2],asked;
    static GpuPresent p;
    measure();
    unsigned across=(unsigned)height*w/h,down=(unsigned)height;
    if (across>(unsigned)width) { across=(unsigned)width; down=(unsigned)width*h/w; }
    p=(GpuPresent){.left=((unsigned)width-across)/2,.top=((unsigned)height-down)/2,.linear=active.value[SET_FILTER]>0,.upscale=active.value[SET_FILTER]==3,.sharpness=settings_number(&active,SET_SHARPNESS),.interval=active.value[SET_DYNAMIC]==1?2:1};
    p.right=p.left+across; p.bottom=p.top+down;
    int open=question[0][0]!=0;
    if ((!active.value[SET_OVERLAY] || !live.lines) && !open) { drawn=0; return &p; }
    enum { PANEL_W=1100,PANEL_H=640 };
    if (!canvas) { canvas=malloc((size_t)AURORA_W*AURORA_H*4); panel=malloc((size_t)PANEL_W*PANEL_H*4); }
    if (!canvas || !panel) return &p;
    if (drawn!=live.serial+1 || asked!=open) {
        const char *lines[8]; unsigned n=0;
        if (open) { lines[n++]=question[0]; lines[n++]=question[1]; } else for (;n<live.lines;n++) lines[n]=live.text[n];
        memset(canvas,0,(size_t)AURORA_W*PANEL_H*4);
        aurora_performance(canvas,lines,n,active.value[SET_OVERLAY]>1 && !open?&ui.perf:NULL,size);
        drawn=live.serial+1; asked=open;
        // Panel coordinates are for 1280 x 720, the canvas has 1.5 times as many pixels. Its corners stay transparent.
        size[0]=size[0]*3/2; size[1]=size[1]*3/2;
        if (size[0]>PANEL_W) size[0]=PANEL_W;
        if (size[1]>PANEL_H) size[1]=PANEL_H;
        for (int y=0;y<size[1];y++) memcpy(panel+(size_t)y*(unsigned)size[0],canvas+(size_t)(y+21)*AURORA_W+24,(size_t)size[0]*4);
    }
    p.overlay=panel; p.overlay_width=(unsigned)size[0]; p.overlay_height=(unsigned)size[1]; p.overlay_left=24; p.overlay_top=21;
    if (24+p.overlay_width>(unsigned)width || 21+p.overlay_height>(unsigned)height) p.overlay=NULL;
    return &p;
}
static int screen_taken; // the GPU device owns the window
static int open_fb(void);
static GpuDevice *make_gpu(void) {
    GpuDevice *d=gpu_drako_create();
    if (!d || active.value[SET_PRESENT] || active.value[SET_FILTER]==2) { if (d) d->present=NULL; return d; }
    framebufferClose(&fb);
    screen_taken=1;
    if (d->open(d,nwindowGetDefault(),(unsigned)width,(unsigned)height,settings_number(&active,SET_BUFFERS))) return d;
    d->present=NULL; // copy through the framebuffer instead
    screen_taken=0;
    ps3_trace("Direct presentation is not available",0);
    if (!open_fb()) application_ended=1;
    return d;
}
static int present_guest(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) { (void)u; return show_pixels(p,w,h,pitch,1); }
static int present_rgba(void *u,const uint8_t *p,unsigned w,unsigned h) { (void)u; return show_pixels(p,w,h,4*w,0); }

// ---- Controllers
static int guest_pad(void *unused,unsigned port,GuestPad *out) {
    (void)unused;
    // Cross circle square triangle L1 R1 L2 R2 L3 R3 start select
    static const uint16_t bits[12]={64,32,128,16,4,8,1,2,0x0200,0x0400,0x0800,0x0100};
    static const u64 place[12]={HidNpadButton_B,HidNpadButton_A,HidNpadButton_Y,HidNpadButton_X,HidNpadButton_L,HidNpadButton_R,HidNpadButton_ZL,HidNpadButton_ZR,HidNpadButton_StickL,HidNpadButton_StickR,HidNpadButton_Plus,HidNpadButton_Minus};
    if (port>3) return 0;
    PadState *p=pads+port;
    memset(out,0,sizeof *out);
    if (!padIsConnected(p)) return 0;
    out->connected=1;
    u64 k=padGetButtons(p);
    for (unsigned i=0;i<12;i++) {
        unsigned from=i;
        if (active.value[SET_LAYOUT]==1 && i<2) from=1-i;           // A confirms
        if (active.value[SET_LAYOUT]==2) from=active.map[i];
        if (k&place[from]) out->buttons|=bits[i];
    }
    if (k&HidNpadButton_Up) out->buttons|=0x1000;
    if (k&HidNpadButton_Right) out->buttons|=0x2000;
    if (k&HidNpadButton_Down) out->buttons|=0x4000;
    if (k&HidNpadButton_Left) out->buttons|=0x8000;
    int zone=(int)settings_number(&active,SET_DEADZONE)*32767/100;
    uint8_t axis[4];
    for (unsigned i=0;i<2;i++) { // the right stick comes first in the PS3 order
        HidAnalogStickState st=padGetStickPos(p,1-i);
        double x=st.x,y=-st.y,r=x*x+y*y;
        if (r<=(double)zone*zone) x=y=0;
        else { double l=__builtin_sqrt(r),s=(l-zone)/(32767.-zone)/l*32767.; x*=s; y*=s; }
        double v[2]={x,y};
        for (unsigned j=0;j<2;j++) { int q=(int)(v[j]/256+128.5); axis[2*i+j]=(uint8_t)(q<0?0:q>255?255:q); }
    }
    out->sticks=(uint32_t)axis[0]<<24|(uint32_t)axis[1]<<16|(uint32_t)axis[2]<<8|axis[3];
    return 1;
}
static void vibrate(unsigned port,float low,float high) {
    HidVibrationValue v[2]={{.amp_low=low,.freq_low=160,.amp_high=high,.freq_high=320},{.amp_low=low,.freq_low=160,.amp_high=high,.freq_high=320}};
    int handheld=!port && padIsHandheld(pads);
    hidSendVibrationValues(vibration[port][handheld],v,2);
}
static void guest_rumble(void *unused,unsigned port,int small,uint8_t large) {
    (void)unused;
    if (port>3 || !active.value[SET_RUMBLE]) return;
    vibrate(port,(float)large/255.f*.8f,small?.5f:0);
    rumbling|=1<<port;
}
static void stop_rumble(void) { for (unsigned i=0;i<4;i++) if (rumbling>>i&1) vibrate(i,0,0); rumbling=0; }
static void open_pads(void) {
    padConfigureInput(4,HidNpadStyleSet_NpadStandard);
    padInitializeDefault(pads);
    static const HidNpadIdType ids[]={HidNpadIdType_No1,HidNpadIdType_No2,HidNpadIdType_No3,HidNpadIdType_No4};
    for (unsigned i=1;i<4;i++) padInitialize(pads+i,ids[i]);
    for (unsigned i=0;i<4;i++) for (unsigned h=0;h<2;h++)
        hidInitializeVibrationDevices(vibration[i][h],2,h?HidNpadIdType_Handheld:ids[i],h?HidNpadStyleTag_NpadHandheld:HidNpadStyleTag_NpadFullKey);
    hidInitializeTouchScreen();
}

// Titles follow the console clock. The small generated programs keep the
// deterministic virtual clock their expected results depend on.
static uint64_t guest_clock(void *unused) { (void)unused; return platform_microseconds(); }
static void guest_idle(void *unused,uint32_t us) { (void)unused; platform_sleep(us); }
static int guest_poll(void *unused) { (void)unused; return keep_running(); }
static int guest_dialog(void *unused,uint32_t type,const char *message) {
    (void)unused;
    static uint32_t *frame; static char drawn[256];
    if (!keep_running()) return 3;
    u64 down=padGetButtonsDown(pads);
    int yes_no=(type>>4&3)==1;
    if (screen_taken) { snprintf(question[0],sizeof question[0],"%s",message); snprintf(question[1],sizeof question[1],"%s",yes_no?"A  Sí      B  No":"A  Aceptar      B  Volver"); }
    else if (strncmp(drawn,message,sizeof drawn-1) && width==AURORA_W) {
        snprintf(drawn,sizeof drawn,"%s",message);
        if (!frame) frame=malloc((size_t)AURORA_W*AURORA_H*4);
        u32 stride=0;
        host_lock(&screen_lock,1);
        uint8_t *dst=frame?framebufferBegin(&fb,&stride):NULL;
        if (dst) {
            memset(frame,0,(size_t)AURORA_W*AURORA_H*4);
            const char *lines[]={ui.titles[aurora_selected(&ui)>=0?aurora_selected(&ui):0].title,drawn,yes_no?"A  Sí      B  No":"A  Aceptar      B  Volver"};
            aurora_overlay(frame,lines,3);
            for (int y=0;y<height;y++) memcpy(dst+(size_t)y*stride,frame+(size_t)y*AURORA_W,AURORA_W*4);
            framebufferEnd(&fb);
        }
        host_unlock(&screen_lock);
    }
    int answer=down&HidNpadButton_A?1:down&HidNpadButton_B?yes_no?2:3:-1;
    if (answer>0) drawn[0]=question[0][0]=0;
    return answer;
}
// The console's own text input.
static int guest_keyboard(void *unused,const uint16_t *say,uint16_t *text,unsigned longest) {
    (void)unused;
    char title[256],start[2048],typed[2048]="";
    ssize_t n=utf16_to_utf8((uint8_t*)title,say,sizeof title-1); title[n<0?0:n]=0;
    n=utf16_to_utf8((uint8_t*)start,text,sizeof start-1); start[n<0?0:n]=0;
    SwkbdConfig k;
    if (R_FAILED(swkbdCreate(&k,0))) return 0;
    swkbdConfigMakePresetDefault(&k);
    swkbdConfigSetHeaderText(&k,title); swkbdConfigSetInitialText(&k,start); swkbdConfigSetStringLenMax(&k,longest);
    Result rc=swkbdShow(&k,typed,sizeof typed);
    swkbdClose(&k);
    if (R_FAILED(rc)) return 0;
    n=utf8_to_utf16(text,(const uint8_t*)typed,longest); text[n<0?0:n]=0;
    return 1;
}
static int show(double);
static void write_reports(const Title *t,const char *error,const Settings *used) {
    char config[512];
    settings_text(used,config,sizeof config);
    FILE *log=fopen(ROOT "last-run.txt","w");
    if (log) {
        fprintf(log,"PS3NX2 %s (%s) %s\nboot=%s\nconfig=%s\n",PS3NX2_VERSION,PS3NX2_COMMIT,t->title,t->path,config);
        if (t->disc[0]) fprintf(log,"id=%s volume_bytes=%llu boot_bytes=%llu status=%s\n",t->id,(unsigned long long)t->volume_bytes,(unsigned long long)t->boot_bytes,t->diagnostic);
        report_write(log,&report,error);
        fclose(log);
    }
    ReportContext x={PS3NX2_VERSION,PS3NX2_COMMIT,t->title,t->id,t->path,config};
    unsigned number;
    if (!history_add(ROOT,&report,error,&x,&number)) ps3_trace("Run history could not be written",0);
    if (!used->value[SET_LOG]) return;
    if ((log=fopen(ROOT "last-run.json","w"))) { report_json(log,&report,error,&x); fclose(log); }
}
static void boot_title(void) {
    int index=aurora_selected(&ui);
    if (index<0) { activity("No hay nada seleccionado"); return; }
    const Title *title=ui.titles+index;
    if (!title->runnable) {
        activity(title->diagnostic[0]?title->diagnostic:"Solo ficha. Falta un USRDIR/EBOOT o BOOT.ELF sin cifrar.");
        FILE *log=title->diagnostic[0]?fopen(ROOT "last-run.txt","w"):NULL;
        if (log) {
            fprintf(log,"PS3NX2 %s ISO\nid=%s\nversion=%s\nvolume_bytes=%llu\nboot=%s\nboot_bytes=%llu\nstatus=%s\n",
                PS3NX2_VERSION,title->id,title->version,(unsigned long long)title->volume_bytes,title->path,(unsigned long long)title->boot_bytes,title->diagnostic);
            fputs(title->boot_report,log);
            fclose(log);
        }
        save_stage((unsigned)index,REPORT_REJECTED,title->diagnostic,0);
        return;
    }
    load_own(title);
    active=ui.own;
    int disc=title->disc[0]!=0;
    const GuestIO io={.present=present_guest,.present_rgba=present_rgba,.audio=play_guest,.pad=guest_pad,.rumble=guest_rumble,.dialog=guest_dialog,
        .budget=UINT64_MAX,.unbounded=1,.clock=guest_clock,.virtual_demos=!disc,.wall=guest_clock,.idle=guest_idle,.poll=guest_poll,
        .gpu=active.value[SET_GRAPHICS]?NULL:make_gpu,.frame=active.value[SET_GRAPHICS] || active.value[SET_PRESENT] || active.value[SET_FILTER]==2?NULL:next_frame,
        .spu_workers=settings_workers(&active,platform_cores()),.rsx_thread=active.value[SET_THREADS]!=0,.audio_thread=active.value[SET_THREADS]!=0,.ppu_lanes=settings_lanes(&active,platform_cores()),.network=active.value[SET_NETWORK],.keyboard=guest_keyboard,.gpu_fps=settings_number(&active,SET_DYNAMIC),.gpu_scale=settings_number(&active,SET_RESOLUTION),
        .ppu_interpreter=active.value[SET_PPU],.spu_interpreter=active.value[SET_SPU],.watchdog_us=(uint64_t)settings_number(&active,SET_WATCHDOG)*1000000,
        .volume=settings_number(&active,SET_VOLUME),.vram=settings_number(&active,SET_VRAM)<<20,.firmware=active.value[SET_MODULES]};
    audio_pages=settings_number(&active,SET_LATENCY);
    snprintf(gpu_title,sizeof gpu_title,"%s",title->id[0]?title->id:""); // shaders this title used before load first
    activity("En ejecución. Mantén  -  y  +  para volver a Aurora.");
    show(4.0);
    memset(&live,0,sizeof live);
    live.at=live.frame=seconds();
    leaving=0;
    ui.perf.count=0; question[0][0]=0;
    const char *err=guest_run_io(title->path,title->disc,&report,&io);
    report.audio_rate=audio_started?sink.rate:0; report.audio_gaps=(unsigned)sink.gaps;
    finish_audio(!err && report.exited);
    platform_parallel_stop();
    if (screen_taken) { screen_taken=0; if (!open_fb()) application_ended=1; }
    stop_rumble();
    write_reports(title,err,&active);
    ui.last=&report; ui.last_error=err; ui.last_title=title->title;
    report.tty[strcspn(report.tty,"\r\n")]=0;
    save_stage((unsigned)index,report_stage(&report,err),report_outcome(&report,err),report.elapsed_us/1000000);
    static CompatEntry entry; char config[512];
    settings_text(&active,config,sizeof config);
    ReportContext x={PS3NX2_VERSION,PS3NX2_COMMIT,title->title,title->id,title->path,config};
    compat_fill(&entry,title,ui.record+index,&report,&x,err,(double)report.elapsed_us/1e6);
    if (!compat_save(ROOT,title,&entry)) ps3_trace("Compatibility entry could not be written",0);
    inspect();
    if (err) snprintf(ui.result[0],192,"%.180s",err);
    else if (report.exited) snprintf(ui.result[0],192,"Terminó con exit %u.  %.140s",(unsigned)report.exit_code,report.tty);
    else if (report.cancelled) snprintf(ui.result[0],192,"Detenido tras %u fotogramas.",report.frames);
    else {
        const char *name=report.missing_nid?hle_name(report.missing_module,report.missing_nid):NULL;
        snprintf(ui.result[0],192,"%.90s   PC %08X   %.60s",report_outcome(&report,NULL),(unsigned)report.pc,name?name:"");
        ui.tab=TAB_REPORT; ui.item[TAB_REPORT]=0; // what stopped it is one screen away
    }
}

// ---- Tests on the console
static void schedule(unsigned display) {
#ifdef PS3NX2_DRAKO3D
    if (!save_line(REQUEST,display ? PS3NX2_VERSION " display" : PS3NX2_VERSION)) { activity("Error al escribir en la SD"); return; }
    activity(display?"Prueba gráfica programada":"Copia GPU de 64 KiB programada");
    strcpy(ui.result[1],"Pulsa + y vuelve a abrir PS3NX2.");
#else
    (void)display;
    activity("Esta compilación no incluye Drako3D");
#endif
}
static void diagnose(unsigned id) {
    int ok=0;
    if (id==0) {
        ok=ppu_selftest();
#ifdef PS3NX2_RPCS3
        ok=ok && rpcs3_ppu_encoding_selftest();
#endif
    } else if (id==1) {
#ifdef PS3NX2_RPCS3
        ok=rpcs3_spu_selftest();
#else
        activity("Esta prueba necesita la compilación con RPCS3"); return;
#endif
    } else if (id==2) ok=elf64_selftest();
    else if (id==3) {
        PlatformProbe p=platform_probe_run();
        activity(platform_probe_ok(&p)?"Plataforma: PASS":"Plataforma: FAIL");
        snprintf(ui.result[1],192,"ABI %zu bits    Heap %zu KiB    Atomics %s",p.pointer_bits,p.heap_bytes/1024,p.atomic64_ok?"OK":"FAIL");
        snprintf(ui.result[2],192,"Reloj %s    Hilos %s",p.clock_ok?"OK":"FAIL",p.thread_ok?"OK":"FAIL");
#ifdef PS3NX2_UAM2
        size_t bytes=0;
        int compiled=ps3nx2_uam2_compute_test(&bytes);
        size_t used=strlen(ui.result[2]);
        snprintf(ui.result[2]+used,192-used,"    UAM2 %s",compiled?"OK":"FAIL");
#endif
        return;
    } else if (id==6) {
        static double asked; double now=seconds(); int clear=asked && now-asked<6; asked=clear?0:now;
        ShaderStore s=shader_store(ROOT,clear);
        activity(clear?"Shaders pendientes borrados":"Caché de shaders");
        snprintf(ui.result[1],192,"%u compilados, %u pendientes, %llu KiB",s.ready,s.pending,s.bytes/1024);
        snprintf(ui.result[2],192,"%s",s.pending?"Compila los pendientes en el ordenador con tools/compile_shaders.sh":"");
        return;
    } else { schedule(id==5); return; }
    snprintf(ui.result[0],192,"%s: %s",aurora_tests[id],ok?"PASS":"FAIL");
    ui.result[1][0]=ui.result[2][0]=0;
}

// ---- Navigation
static void export_report(void) {
    if (!ui.last) { activity("Todavía no hay ningún informe"); return; }
    char name[96],out[256],key[64]="titulo"; time_t now=(time_t)platform_wall_time().seconds; struct tm *d=gmtime(&now);
    for (unsigned i=0;i<ui.count;i++) if (ui.last_title==ui.titles[i].title) title_key(ui.titles+i,key);
    strftime(name,24,"%Y%m%d-%H%M%S",d);
    char full[128]; snprintf(full,sizeof full,"%s-%s",key,name);
    static const char *const files[]={"last-run.txt","last-run.json","config.ini","PS3NX2-gpu.log","intro.txt"};
    mkdir(ROOT "export",0777); mkdir(ROOT "import",0777);
    int read=compat_import(ROOT,ROOT "import/compat.jsonl"),known=compat_export(ROOT,ROOT "export/compat.jsonl"); // the database travels with the reports
    if (read>0 || known>0) { char note[96]; snprintf(note,sizeof note,"Compatibilidad: %d fichas exportadas, %d leídas",known<0?0:known,read<0?0:read); ps3_trace(note,0); snprintf(ui.result[2],sizeof ui.result[2],"%s",note); }
    if (history_export(ROOT,full,files,5,out)) { activity("Informe exportado"); snprintf(ui.result[1],sizeof ui.result[1],"%.180s",out); } else activity("No se pudo exportar el informe");
    ui.tab=TAB_TESTS; // its panel shows the message
}
static void search(void) {
    SwkbdConfig k; char text[32]="";
    if (ui.search[0]) { ui.search[0]=0; ui.item[ui.tab]=0; activity("Búsqueda borrada"); return; }
    if (R_FAILED(swkbdCreate(&k,0))) { activity("El teclado no está disponible"); return; }
    swkbdConfigMakePresetDefault(&k); swkbdConfigSetHeaderText(&k,"Buscar un título o identificador"); swkbdConfigSetStringLenMax(&k,sizeof text-1);
    if (R_SUCCEEDED(swkbdShow(&k,text,sizeof text))) { snprintf(ui.search,sizeof ui.search,"%s",text); ui.item[ui.tab]=0; }
    swkbdClose(&k);
}
static void mark_title(void) { // only the user can say that a title reached a menu or can be played
    int i=aurora_selected(&ui);
    if (i<0) return;
    Record *r=ui.record+i;
    if (r->stage<REPORT_DRAWS+1) { activity("Solo se puede marcar un título cuya última ejecución haya dibujado"); return; }
    static const uint8_t next[]={4,2,3,0,1}; // intro, menu, in game, playable
    r->mark=next[r->mark<5?r->mark:0];
    record_save(r,ROOT,ui.titles+i);
    activity(r->mark?"Estado marcado a mano. Púlsalo otra vez para cambiarlo.":"Marca retirada");
}
static void favorite(void) {
    int i=aurora_selected(&ui);
    if (i<0) return;
    ui.record[i].favorite=!ui.record[i].favorite;
    record_save(ui.record+i,ROOT,ui.titles+i);
    unsigned at[CATALOG_MAX],n=aurora_titles(&ui,ui.tab,at);
    for (unsigned k=0;k<n;k++) if (at[k]==(unsigned)i) ui.item[ui.tab]=k; // follow it to its new place
}
static void change(int by) {
    unsigned i=ui.item[TAB_SETTINGS];
    Settings *s=ui.editing?&ui.own:&ui.global;
    if (i<SET_COUNT) settings_step(s,i,by);
    else { i-=SET_COUNT; s->value[SET_LAYOUT]=2; s->map[i]=(uint8_t)((s->map[i]+(by>0?1:11))%12); }
    save_settings();
}
static void activate(void) {
    if (ui.tab<=TAB_DEMOS) boot_title();
    else if (ui.tab==TAB_SETTINGS) change(1);
    else if (ui.tab==TAB_TESTS) diagnose(ui.item[TAB_TESTS]);
}
static unsigned demo_tab(int index) { return !ui.titles[index].disc[0] && !ui.titles[index].diagnostic[0]?TAB_DEMOS:TAB_GAMES; }
static void go(unsigned tab) { ui.tab=tab; ui.editing=0; }
static void input(u64 k) {
    unsigned n=aurora_items(&ui),*at=&ui.item[ui.tab];
    int library=ui.tab<=TAB_DEMOS,columns=library && !ui.list?4:1;
    if (*at>=n) *at=n?n-1:0;
    if (k&(HidNpadButton_L|HidNpadButton_R)) go((ui.tab+(k&HidNpadButton_R?1:TABS-1))%TABS);
    else if (k&(HidNpadButton_AnyUp|HidNpadButton_AnyDown)) {
        if (!n || ui.tab==TAB_REPORT) return;
        int to=(int)*at+(k&HidNpadButton_AnyDown?columns:-columns);
        if (columns==1) *at=(unsigned)((to+(int)n)%(int)n);
        else if (to>=0 && to<(int)n) *at=(unsigned)to;
        else if (to>=(int)n && *at/4<(n-1)/4) *at=n-1;
    } else if (k&(HidNpadButton_AnyLeft|HidNpadButton_AnyRight)) {
        int by=k&HidNpadButton_AnyRight?1:-1;
        if (ui.tab==TAB_SETTINGS) change(by);
        else if (n) *at=(unsigned)(((int)*at+by+(int)n)%(int)n);
    } else if (library && k&HidNpadButton_ZL) favorite();
    else if (library && k&HidNpadButton_ZR) { if (++ui.sort==SORTS) { ui.sort=SORT_NAME; ui.favorites=!ui.favorites; } *at=0; }
    else if (library && k&HidNpadButton_StickL) search();
    else if (library && k&HidNpadButton_StickR) mark_title();
    else if (ui.tab==TAB_REPORT && k&HidNpadButton_X) export_report();
    else if (k&HidNpadButton_A) activate();
    else if (k&HidNpadButton_B) { if (ui.editing) { ui.tab=demo_tab(ui.editing-1); ui.editing=0; } }
    else if (k&HidNpadButton_X) {
        if (library) ui.list=!ui.list;
        else if (ui.tab==TAB_SETTINGS) { if (ui.editing) ui.own=ui.global; else settings_defaults(&ui.global); save_settings(); }
    } else if (k&HidNpadButton_Y) {
        int index=aurora_selected(&ui);
        if (library && index>=0) { load_own(ui.titles+index); ui.editing=index+1; ui.tab=TAB_SETTINGS; ui.item[TAB_SETTINGS]=0; }
    } else if (k&HidNpadButton_Minus && library) { scan_files(); activity("Biblioteca actualizada"); }
    if (ui.tab<=TAB_DEMOS) inspect();
}
static int touch(void) { // 1 when something changed
    static int held;
    HidTouchScreenState st={0};
    int down=hidGetTouchScreenStates(&st,1) && st.count>0,start=down && !held;
    held=down;
    if (!start) return 0;
    switch (aurora_touch(&ui,(int)st.touches[0].x,(int)st.touches[0].y)) {
    case 0: return 0;
    case 2: activate(); break;
    case 3: change(-1); break;
    case 4: change(1); break;
    }
    return 1;
}
static int open_fb(void) {
    NWindow *win=nwindowGetDefault();
    if(!win) return 0;
    for(int attempt=0;attempt<2;attempt++) {
        if(attempt) { width=1280; height=720; }
        nwindowSetDimensions(win,(u32)width,(u32)height);
        if(R_FAILED(framebufferCreate(&fb,win,(u32)width,(u32)height,PIXEL_FORMAT_RGBA_8888,2))) continue;
        if(R_SUCCEEDED(framebufferMakeLinear(&fb))) return 1;
        framebufferClose(&fb);
    }
    return 0;
}
static double render_end;
static int show(double t) {
    const uint32_t *pixels=aurora_render(&ui,t);
    render_end=seconds();
    u32 stride=0;
    uint8_t *dst=framebufferBegin(&fb,&stride);
    if(!dst) return 0;
    if(stride<(u32)width*4) { framebufferEnd(&fb); return 0; }
    scale_image(dst,stride,(unsigned)width,(unsigned)height,(const uint8_t*)pixels,AURORA_W*4,AURORA_W,AURORA_H,0,1);
    framebufferEnd(&fb);
    return 1;
}
int main(int argc, char **argv) {
    (void)argc; (void)argv;
#ifdef PS3NX2_DRAKO3D
    ps3_trace("PS3NX2 " PS3NX2_VERSION " startup", 0);
    int request = consume_request();
    if (request == 1) return run_copy();
    if (request == 2) {
        if (log_error) return 1;
        int sent = ps3_present();
        ps3_trace(sent ? "Display submitted" : "Display failed", sent ? 0 : 1);
        return 0;
    }
    ps3_trace("BEGIN Aurora",0);
    FILE *f=fopen(STATUS,"r");
    if(f) {
        if(fgets(ui.gpu,sizeof ui.gpu,f)) ui.gpu[strcspn(ui.gpu,"\r\n")]=0;
        fclose(f);
    }
#endif
    settings_defaults(&ui.global);
    settings_load(&ui.global,ROOT "config.ini");
    ui.own=ui.global;
    scan_files();
    activity("Biblioteca lista");
    if(!aurora_init()) return 1;
    if(!open_fb()) { aurora_free(); return 1; }
    open_pads();
    double start=seconds();
    int intro=1,rc=0;
    unsigned frames=0,slow=0;
    double render=0,present=0,worst=0;
    while(appletMainLoop()) {
        padUpdate(pads);
        u64 k=padGetButtonsDown(pads);
        double begin=seconds(),t=begin-start;
        int measuring=intro;
        if(intro) {
            if(t>=3.45 || (t>0.6 && k)) intro=0;
        } else {
            if(k&HidNpadButton_Plus) break;
            if(!k && !touch()) { svcSleepThread(16000000); continue; }
            if(k) input(k);
            if(application_ended) break;
        }
        if(!show(intro?t:4.0)) {rc=1;break;}
        if (measuring) {
            double end=seconds(),ms=1000*(end-begin);
            render+=1000*(render_end-begin);
            present+=1000*(end-render_end);
            if (ms>worst) worst=ms;
            if (ms>20) ++slow;
            ++frames;
            if (!intro) {
                FILE *log=fopen(ROOT "intro.txt","w");
                if (log) {
                    fprintf(log,PS3NX2_VERSION " %dx%d skipped=%d frames=%u over20ms=%u\n"
                            "mean_render_ms=%.2f mean_present_ms=%.2f max_total_ms=%.2f\n",
                            width,height,t<3.45,frames,slow,render/frames,present/frames,worst);
                    fclose(log);
                }
            }
        }
    }
    framebufferClose(&fb);
    aurora_free();
    return rc;
}
