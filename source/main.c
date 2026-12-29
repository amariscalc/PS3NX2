// SPDX-License-Identifier: MIT
#include <switch.h>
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

static void show_status(void) {
    FILE *f = fopen(STATUS, "r");
    char line[64];
    if (f) {
        if (fgets(line, sizeof line, f)) printf("Last GPU copy: %s", line);
        fclose(f);
    }
    if (log_error) printf("Log error: %d\n", log_error);
    puts("Y: schedule 64 KiB GPU copy on next launch");
#ifdef PS3NX2_SHADERS
    puts("R: schedule UAM2 triangle (6 seconds)");
#else
    puts("R: schedule color bars (6 seconds)");
#endif
}
#endif
#ifdef PS3NX2_UAM2
#include "uam2_shader.h"
#endif

#define ROOT "sdmc:/switch/PS3NX2/"
static char files[32][128] = {"BOOT.ELF"};
static unsigned selected, count = 1;

static void scan_files(void) {
    DIR *dir=opendir(ROOT);
    if (!dir) return;
    struct dirent *e;
    while (count<32 && (e=readdir(dir))) {
        size_t n=strlen(e->d_name);
        if (n<5 || n>=sizeof files[0] || strcasecmp(e->d_name+n-4,".elf") ||
            !strcasecmp(e->d_name,"BOOT.ELF") || strchr(e->d_name,'/') ||
            strchr(e->d_name,':')) continue;
        memcpy(files[count++],e->d_name,n+1);
    }
    closedir(dir);
}

static void boot_elf(void) {
    static GuestReport r;
    char path[192];
    snprintf(path,sizeof path,ROOT "%s",files[selected]);
    printf("Loading %s\n",path);
    consoleUpdate(NULL);
    const char *err = guest_run_file(path,&r);
    FILE *log=fopen(ROOT "last-run.txt","w");
    if (log) {
        fprintf(log,"PS3NX2 %s %s\n%s\nentry=%08X toc=%08X pc=%08X opcode=%08X steps=%llu last_sc=%llu exited=%d exit=%u\n%s\n",
            PS3NX2_VERSION,files[selected],err ? err : ppu_status(r.status),
            (unsigned)r.entry,(unsigned)r.toc,(unsigned)r.pc,(unsigned)r.opcode,
            (unsigned long long)r.steps,(unsigned long long)r.syscall_id,r.exited,(unsigned)r.exit_code,r.tty);
        fclose(log);
    } else puts("Cannot write last-run.txt");
    if (err) { puts(err); return; }
    printf("Entry %08X TOC %08X\n%s\n", (unsigned)r.entry,(unsigned)r.toc,r.tty);
    printf("%s after %llu steps | PC %08X op %08X\n",ppu_status(r.status),
           (unsigned long long)r.steps,(unsigned)r.pc,(unsigned)r.opcode);
    if (r.exited) printf("LV2 exit: %u\n",(unsigned)r.exit_code);
    else if (r.opcode == 0x44000002u) printf("LV2 call: %llu\n",(unsigned long long)r.syscall_id);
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
    ps3_trace("BEGIN consoleInit", 0);
#endif
    if (!consoleInit(NULL)) return 1;
#ifdef PS3NX2_DRAKO3D
    ps3_trace("END consoleInit", 0);
#endif
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    printf("PS3NX2 " PS3NX2_VERSION " - diagnostics\n");
    printf("Author: @amariscalc\nArchitecture: AArch64 / libounce\n");
#ifdef PS3NX2_RPCS3
    printf("D-pad up: isolated SPU test\n");
    printf("PPU fields and dispatch lookup: RPCS3\nExecution: experimental interpreter\n");
#else
    printf("PPU fields: local bootstrap (upstream disabled)\n");
#endif
#ifdef PS3NX2_DRAKO3D
    ps3_trace("Menu ready", 0);
    show_status();
    int first_frame = 1;
#else
    printf("Graphics: not enabled (WITH_DRAKO3D=1)\n");
#endif
#ifdef PS3NX2_UAM2
    printf("Shaders: UAM2 runtime; L: compile synthetic compute shader\n");
#else
    printf("Shaders: not enabled (WITH_UAM2=1)\n");
#endif
    printf("No PS3 game execution or RSX renderer yet.\n\n");
    scan_files();
    printf("D-pad left/right: select | ZL: run BOOT.ELF\nA: execute synthetic PowerPC program\nX: load and interpret synthetic ELF\nB: test host runtime capabilities\n+ : return to hbmenu\n\n");
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;
        if (down & (HidNpadButton_Left|HidNpadButton_Right)) {
            selected=(selected+((down&HidNpadButton_Right)?1:count-1))%count;
            printf("ELF %u/%u: %s\n",selected+1,count,files[selected]);
        }
        if (down & HidNpadButton_ZL) boot_elf();
#ifdef PS3NX2_RPCS3
        if (down & HidNpadButton_Up) printf("SPU local store: %s\n",rpcs3_spu_selftest() ? "PASS" : "FAIL");
#endif
        if (down & HidNpadButton_A) {
#ifdef PS3NX2_RPCS3
            printf("RPCS3 opcode encoder: %s\n",
                   rpcs3_ppu_encoding_selftest() ? "PASS" : "FAIL");
#endif
            printf("PPU test (expected result 42): %s\n", ppu_selftest() ? "PASS" : "FAIL");
        }
#ifdef PS3NX2_DRAKO3D
        if (down & HidNpadButton_R) {
            puts(save_line(REQUEST, PS3NX2_VERSION " display")
                 ? "Display scheduled. Press + and relaunch."
                 : "Cannot save request on SD.");
        } else if (down & HidNpadButton_Y) {
            puts(save_line(REQUEST, PS3NX2_VERSION)
                 ? "Scheduled. Press + and relaunch twice to see the result."
                 : "Cannot save request on SD.");
        }
#endif
#ifdef PS3NX2_UAM2
        if (down & HidNpadButton_L) {
            size_t bytes = 0;
            int ok = ps3nx2_uam2_compute_test(&bytes);
            printf("UAM2 compute shader to DKSH: %s (%zu bytes)\n",
                   ok ? "PASS" : "FAIL", bytes);
        }
#endif
        if (down & HidNpadButton_X)
            printf("ELF loader + PPU (expected 42): %s\n", elf64_selftest() ? "PASS" : "FAIL");
        if (down & HidNpadButton_B) {
            PlatformProbe probe = platform_probe_run();
            platform_probe_print(stdout, &probe);
        }
#ifdef PS3NX2_DRAKO3D
        if (first_frame) ps3_trace("BEGIN first consoleUpdate", 0);
#endif
        consoleUpdate(NULL);
#ifdef PS3NX2_DRAKO3D
        if (first_frame) ps3_trace("END first consoleUpdate", 0);
        first_frame = 0;
#endif
    }
    consoleExit(NULL);
    return 0;
}
