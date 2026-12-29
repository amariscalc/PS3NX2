#define _POSIX_C_SOURCE 200809L
// SPDX-License-Identifier: MIT
#include <switch.h>
#include <switch/services/audout.h>
#include <stdio.h>
#include <dirent.h>
#include <strings.h>
#include <string.h>
#include "ppu.h"
#include "guest.h"
#include "elf64.h"
#include "platform_probe.h"
#ifdef PS3NX2_RPCS3
#include "rpcs3_ppu.h"
#endif
#ifdef PS3NX2_DRAKO3D
#include "drako_transfer.h"
#include <drako3d.h>
#include <errno.h>
#include <string.h>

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

#define ROOT "sdmc:/switch/PS3NX2/"
#include "aurora.h"
#include <time.h>
static Aurora ui;
static void activity(const char *msg) {
    memset(ui.result,0,sizeof ui.result);
    snprintf(ui.result[0],sizeof ui.result[0],"%s",msg);
}

static void scan_files(void) {
    ui.count=catalog_scan(ui.titles,ROOT);
    ui.selected=0;
}

#include "audio_out.inc"
static PadState pad;
static int application_ended;
static int present_guest(void *,const uint8_t *,unsigned,unsigned,unsigned);
static uint16_t guest_buttons(void *unused) {
    (void)unused;
    u64 k=padGetButtons(&pad);
    return ((k&HidNpadButton_Minus)?0x0100:0) |
           ((k&HidNpadButton_Up)?0x1000:0) | ((k&HidNpadButton_Right)?0x2000:0) |
           ((k&HidNpadButton_Down)?0x4000:0) | ((k&HidNpadButton_Left)?0x8000:0) |
           ((k&HidNpadButton_ZL)?1:0) | ((k&HidNpadButton_ZR)?2:0) |
           ((k&HidNpadButton_L)?4:0) | ((k&HidNpadButton_R)?8:0) |
           ((k&HidNpadButton_X)?16:0) | ((k&HidNpadButton_A)?32:0) |
           ((k&HidNpadButton_B)?64:0) | ((k&HidNpadButton_Y)?128:0);
}
static uint32_t guest_sticks(void *unused) {
    (void)unused;
    uint32_t value=0;
    for (int i=1;i>=0;i--) {
        HidAnalogStickState stick=padGetStickPos(&pad,(unsigned)i);
        int x=stick.x,y=stick.y;
        if (x>-4096 && x<4096) x=0;
        if (y>-4096 && y<4096) y=0;
        value=(value<<16)|(((unsigned)(x+32768)>>8)<<8)|((unsigned)(32767-y+(y==0))>>8);
    }
    return value;
}
static void boot_elf(void) {
    static GuestReport r;
    const Title *title=ui.titles+ui.selected;
    if (!ui.count) { activity("No hay archivos ELF"); return; }
    if(!title->runnable) {
        activity(title->title);
        if (title->diagnostic[0]) {
            snprintf(ui.result[1],192,"%s",title->diagnostic);
            FILE *log=fopen(ROOT "last-run.txt","w");
            if (log) {
                fprintf(log,"PS3NX2 %s ISO\nid=%s\nversion=%s\nvolume_bytes=%llu\nboot=%s\nboot_bytes=%llu\nstatus=%s\n",
                    PS3NX2_VERSION,title->id,title->version,(unsigned long long)title->volume_bytes,
                    title->path,(unsigned long long)title->boot_bytes,title->diagnostic);
                fputs(title->boot_report,log);
                fclose(log);
            }
        } else strcpy(ui.result[1],"Solo ficha. Falta USRDIR/BOOT.ELF compatible.");
        snprintf(ui.result[2],192,"%s   %s   %s",title->id,title->version,title->category);
        return;
    }
    const GuestIO io={NULL,present_guest,guest_buttons,play_guest,guest_sticks};
    const char *err=guest_run_io(title->path,title->disc,&r,&io);
    finish_audio(!err && r.exited);
    FILE *log=fopen(ROOT "last-run.txt","w");
    if (log) {
        fprintf(log,"PS3NX2 %s %s\n%s\nentry=%08X toc=%08X pc=%08X opcode=%08X steps=%llu last_sc=%llu exited=%d exit=%u\n%s\n",
            PS3NX2_VERSION,title->title,err ? err : ppu_status(r.status),
            (unsigned)r.entry,(unsigned)r.toc,(unsigned)r.pc,(unsigned)r.opcode,
            (unsigned long long)r.steps,(unsigned long long)r.syscall_id,r.exited,(unsigned)r.exit_code,r.tty);
        if (title->diagnostic[0])
            fprintf(log,"ISO id=%s volume_bytes=%llu boot=%s boot_bytes=%llu\n",title->id,
                (unsigned long long)title->volume_bytes,title->path,(unsigned long long)title->boot_bytes);
        fprintf(log,"image_bytes=%u arena_bytes=%u tls_bytes=%u\n",r.image_size,r.arena_size,r.tls_size);
        fprintf(log,"SPU steps=%u pc=%08X op=%08X GET=%u PUT=%u mailbox=%u/%u\n",
            (unsigned)r.spu.steps,(unsigned)r.spu.pc,(unsigned)r.spu.opcode,
            (unsigned)r.spu.get_bytes,(unsigned)r.spu.put_bytes,(unsigned)r.spu.received,(unsigned)r.spu.sent);
        fprintf(log,"PPU thread=%08X workers=%u switches=%u joins=%u\n",(unsigned)r.thread_id,r.workers,r.switches,r.joins);
        fprintf(log,"triangles=%u fragments=%u audio_blocks=%u jit_steps=%u\n",
            r.triangles,r.fragments,r.audio_blocks,r.jit_steps);
        fprintf(log,"vertices=%u indices=%u textured_fragments=%u clipped=%u jit_blocks=%u\n",
            r.vertices,r.indices,r.texels,r.clipped,r.jit_blocks);
        fprintf(log,"RSX methods=%u clears=%u last=%04x\n",r.methods,r.clears,r.last_method);
        fprintf(log,"GCM frames=%u size=%ux%u pad_reads=%u\n",r.frames,r.width,r.height,r.polls);
        fprintf(log,"VFS opens=%u bytes=%u\n",r.opens,r.bytes);
        fprintf(log,"decoded_hits=%u decoded_transfers=%u decoded_branches=%u\n",
            r.decoded_hits,r.decoded_transfers,r.decoded_branches);
        fprintf(log,"decoded_steps=%u\n",r.decoded_steps);
        fprintf(log,"jit_backend=%s candidates=%u failure=%s result=%08X pc=%08X\n",
            r.jit_backend?r.jit_backend:"not_started",r.jit_candidates,
            r.jit_failure?r.jit_failure:"none",(unsigned)r.jit_result,(unsigned)r.jit_pc);
        fprintf(log,"prx_deferred=%u missing_module=%s missing_nid=%08X return_pc=%08X\n",
            r.deferred,r.missing_module,(unsigned)r.missing_nid,(unsigned)r.missing_lr);
        if(r.imports) fprintf(log,"PRX imports=%u first=%s NID=%08X\n",r.imports,r.module,(unsigned)r.nid);
        fclose(log);
    }
    activity(err ? err : title->title);
    if (err) {
        if(r.imports) snprintf(ui.result[1],192,"%u imports   /   %s   /   NID %08X",r.imports,r.module,(unsigned)r.nid);
        return;
    }
    snprintf(ui.result[1],192,"%s   /   %llu pasos   /   PC %08X   /   Op %08X",
        ppu_status(r.status),(unsigned long long)r.steps,(unsigned)r.pc,(unsigned)r.opcode);
    r.tty[strcspn(r.tty,"\r\n")]=0;
    if (r.missing_lr || r.missing_module[0])
        snprintf(ui.result[2],192,"PRX   %s   /   NID %08X   /   LR %08X",r.missing_module,
            (unsigned)r.missing_nid,(unsigned)r.missing_lr);
    else if (r.texels && r.exited && r.tty[0])
        snprintf(ui.result[2],192,"%.100s   /   LV2 exit %u   /   %u fotogramas",
            r.tty,(unsigned)r.exit_code,r.frames);
    else if (r.texels && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   %u fotogramas   /   %u índices   /   %u triángulos",
            (unsigned)r.exit_code,r.frames,r.indices,r.triangles);
    else if (r.triangles && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   Triángulos %u   /   Fragmentos %u   /   JIT %u",
            (unsigned)r.exit_code,r.triangles,r.fragments,r.jit_steps);
    else if (r.audio_blocks && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   Audio %u bloques   /   48 kHz estéreo",
            (unsigned)r.exit_code,r.audio_blocks);
    else if(r.frames && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   %u x %u   /   %u fotogramas   /   Mando %u",
            (unsigned)r.exit_code,r.width,r.height,r.frames,r.polls);
    else if(r.opens && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   VFS %u archivos   /   %u bytes",(unsigned)r.exit_code,r.opens,r.bytes);
    else if (r.spu.steps && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   SPU %u   /   GET %u    PUT %u   /   Buzones %u - %u",
            (unsigned)r.exit_code,(unsigned)r.spu.steps,(unsigned)r.spu.get_bytes,(unsigned)r.spu.put_bytes,
            (unsigned)r.spu.received,(unsigned)r.spu.sent);
    else if (r.spu.steps || r.spu.opcode)
        snprintf(ui.result[2],192,"SPU PC %08X   /   Op %08X   /   %u pasos",
            (unsigned)r.spu.pc,(unsigned)r.spu.opcode,(unsigned)r.spu.steps);
    else if (r.workers && r.exited)
        snprintf(ui.result[2],192,"LV2 exit %u   /   PPU auxiliares %u   /   Cambios %u   /   Joins %u",
            (unsigned)r.exit_code,r.workers,r.switches,r.joins);
    else if (r.exited) snprintf(ui.result[2],192,"LV2 exit %u    %.140s",(unsigned)r.exit_code,r.tty);
    else snprintf(ui.result[2],192,"Última llamada LV2   %llu",(unsigned long long)r.syscall_id);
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
        activity("SPU requiere RPCS3"); return;
#endif
    } else ok=elf64_selftest();
    const char *names[]={"PPU","SPU local store","ELF + PPU"};
    activity(names[id]);
    strcpy(ui.result[1],ok?"PASS":"FAIL");
}

static void schedule(unsigned display) {
#ifdef PS3NX2_DRAKO3D
    if (!save_line(REQUEST,display ? PS3NX2_VERSION " display" : PS3NX2_VERSION)) {
        activity("Error al escribir en la SD"); return;
    }
    activity(display?"Prueba gráfica programada":"Copia GPU de 64 KiB programada");
    strcpy(ui.result[1],"Pulsa + y vuelve a abrir PS3NX2.");
#else
    (void)display;
    activity("Drako3D desactivado");
#endif
}

static void input(u64 k) {
    if(k & (HidNpadButton_Up|HidNpadButton_Down)) {
        ui.tab=(ui.tab+(k&HidNpadButton_Down?1:2))%3;
        ui.test=0;
    } else if(k & (HidNpadButton_Left|HidNpadButton_Right)) {
        unsigned n=ui.tab==0?ui.count:ui.tab==1?3:2;
        unsigned *index=ui.tab?&ui.test:&ui.selected;
        if(n) *index=(*index+(k&HidNpadButton_Right?1:n-1))%n;
    } else if(k&HidNpadButton_A) {
        if(!ui.tab) boot_elf();
        else if(ui.tab==1) diagnose(ui.test);
        else schedule(!ui.test);
    } else if(k&HidNpadButton_Minus) {
        scan_files(); ui.tab=0; activity("Biblioteca actualizada");
    } else if(k&HidNpadButton_ZL) boot_elf();
    else if(k&HidNpadButton_ZR) diagnose(1);
    else if(k&HidNpadButton_X) diagnose(2);
    else if(k&HidNpadButton_R) schedule(1);
    else if(k&HidNpadButton_Y) schedule(0);
#ifdef PS3NX2_UAM2
    else if(k&HidNpadButton_L) {
        size_t bytes=0;
        activity(ps3nx2_uam2_compute_test(&bytes)?"UAM2 PASS":"UAM2 FAIL");
    }
#endif
    else if(k&HidNpadButton_B) {
        PlatformProbe p=platform_probe_run();
        activity(platform_probe_ok(&p)?"Sistema   /   PASS":"Sistema   /   FAIL");
        snprintf(ui.result[1],192,"ABI %zu bits    Heap %zu KiB    Atomics %s",p.pointer_bits,p.heap_bytes/1024,p.atomic64_ok?"OK":"FAIL");
        snprintf(ui.result[2],192,"Reloj %s    Hilos %s",p.clock_ok?"OK":"FAIL",p.thread_ok?"OK":"FAIL");
    }
}

static Framebuffer fb;
static int width=AURORA_W, height=AURORA_H;
static int open_fb(void) {
    NWindow *win=nwindowGetDefault();
    if(!win) return 0;
    for(int attempt=0;attempt<2;attempt++) {
        if(attempt) { width=1280; height=720; }
        nwindowSetDimensions(win,width,height);
        if(R_FAILED(framebufferCreate(&fb,win,width,height,PIXEL_FORMAT_RGBA_8888,2))) continue;
        if(R_SUCCEEDED(framebufferMakeLinear(&fb))) return 1;
        framebufferClose(&fb);
    }
    return 0;
}
static int present_guest(void *unused,const uint8_t *pixels,unsigned w,unsigned h,unsigned pitch) {
    (void)unused;
    if (!appletMainLoop()) { application_ended=1; return 0; }
    padUpdate(&pad);
    if (padGetButtonsDown(&pad)&HidNpadButton_Plus) return 0;
    u32 stride=0;
    unsigned char *dst=framebufferBegin(&fb,&stride);
    if (!dst) return 0;
    if (stride<(u32)width*4) { framebufferEnd(&fb); return 0; }
    unsigned cols[1920];
    for (int x=0;x<width;x++) cols[x]=4*((unsigned)x*w/(unsigned)width);
    unsigned last=h;
    for (int y=0;y<height;y++) {
        unsigned sy=(unsigned)y*h/(unsigned)height;
        uint32_t *row=(uint32_t*)(dst+(size_t)y*stride);
        if (sy==last) memcpy(row,dst+(size_t)(y-1)*stride,(size_t)width*4);
        else {
            const uint8_t *src=pixels+(size_t)sy*pitch;
            for (int x=0;x<width;x++) row[x]=guest_rgba(src+cols[x]);
        }
        last=sy;
    }
    framebufferEnd(&fb);
    return 1;
}
static double seconds(void);
static double render_end;
static int show(double t) {
    const uint32_t *pixels=aurora_render(&ui,t);
    render_end=seconds();
    u32 stride=0;
    unsigned char *dst=framebufferBegin(&fb,&stride);
    if(!dst) return 0;
    if(stride<(u32)width*4) { framebufferEnd(&fb); return 0; }
    for(int y=0;y<height;y++) {
        uint32_t *row=(uint32_t*)(dst+(size_t)y*stride);
        const uint32_t *src=pixels+(y*AURORA_H/height)*AURORA_W;
        if(width==AURORA_W) memcpy(row,src,width*4);
        else for(int x=0;x<width;x++) row[x]=src[x*AURORA_W/width];
    }
    framebufferEnd(&fb);
    return 1;
}
static double seconds(void) {
    struct timespec t={0};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec+t.tv_nsec/1e9;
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
    strcpy(ui.gpu,"Sin resultados");
    if(f) {
        if(fgets(ui.gpu,sizeof ui.gpu,f)) ui.gpu[strcspn(ui.gpu,"\r\n")]=0;
        fclose(f);
    }
#endif
    scan_files();
    activity("Biblioteca lista");
    strcpy(ui.result[1],"Selecciona un ejecutable con la cruceta.");
    if(!aurora_init()) return 1;
    if(!open_fb()) { aurora_free(); return 1; }
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    double start=seconds();
    int intro=1,rc=0;
    unsigned frames=0,slow=0;
    double render=0,present=0,worst=0;
    while(appletMainLoop()) {
        padUpdate(&pad);
        u64 k=padGetButtonsDown(&pad);
        double begin=seconds(),t=begin-start;
        int measuring=intro;
        if(intro) {
            if(t>=3.45 || (t>0.6 && k)) intro=0;
        } else {
            if(k&HidNpadButton_Plus) break;
            if(!k) { svcSleepThread(16000000); continue; }
            input(k);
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
