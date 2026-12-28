// SPDX-License-Identifier: MIT
#include <switch.h>
#include <stdio.h>
#include "ppu.h"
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

static int logging = 1;
static int ready, sd_error;
static char history[64][96];
static unsigned used;
static int probing;

void ps3_trace(const char *step, unsigned rc) {
    if (!probing) return;
    if (used < 64) {
        snprintf(history[used], sizeof history[0], "%.77s  0x%08X", step, rc);
        ++used;
    }
    if (!logging) return;
    FILE *f = fopen("sdmc:/PS3NX2-gpu.log", "a");
    int err = 0;
    if (!f) err = errno ? errno : EIO;
    else {
        if (fprintf(f, "%s 0x%08X\n", step, rc) < 0)
            err = errno ? errno : EIO;
        if (fclose(f) && !err) err = errno ? errno : EIO;
    }
    if (err) {
        logging = 0;
        sd_error = err;
    }
}

static void report_gpu(void *data, const char *ctx, DkResult rc, const char *msg) {
    (void)data;
    char line[80];
    snprintf(line, sizeof line, "%.28s: %.45s", ctx ? ctx : "GPU", msg ? msg : "");
    ps3_trace(line, (unsigned)rc);
}

static void probe_gpu(void) {
    DkDeviceMaker maker;
    dkDeviceMakerDefaults(&maker);
    maker.cbDebug = report_gpu;
    probing = 1;
    ps3_trace("BEGIN dkDeviceCreate", 0);
    DkDevice dev = dkDeviceCreate(&maker);
    if (dev) {
        ps3_trace("BEGIN dkDeviceDestroy", 0);
        dkDeviceDestroy(dev);
        ready = 1;
        ps3_trace("END dkDeviceDestroy", 0);
    }
    ps3_trace(ready ? "Device PASS" : "Device FAIL", ready ? 0 : 1);
    probing = 0;
}
#endif
#ifdef PS3NX2_UAM2
#include "uam2_shader.h"
#endif

int main(int argc, char **argv) {
    (void)argc; (void)argv;
#ifdef PS3NX2_DRAKO3D
    probing = 1;
    ps3_trace("PS3NX2 " PS3NX2_VERSION " pre-console", 0);
    probe_gpu();
    probing = 1;
    ps3_trace("BEGIN consoleInit", 0);
    if (!consoleInit(NULL)) {
        ps3_trace("consoleInit failed", 1);
        return 1;
    }
    ps3_trace("END consoleInit", 0);
    probing = 0;
#else
    consoleInit(NULL);
#endif
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    printf("PS3NX2 " PS3NX2_VERSION " - diagnostics\n");
    printf("Author: @amariscalc\nArchitecture: AArch64 / libounce\n");
#ifdef PS3NX2_RPCS3
    printf("PPU fields and dispatch lookup: RPCS3\nExecution: experimental interpreter\n");
#else
    printf("PPU fields: local bootstrap (upstream disabled)\n");
#endif
#ifdef PS3NX2_DRAKO3D
    if (logging) printf("SD write OK: sdmc:/PS3NX2-gpu.log\n");
    else printf("SD errno=%d (%s)\n", sd_error, strerror(sd_error));
    for (unsigned i = used > 14 ? used - 14 : 0; i < used; ++i)
        puts(history[i]);
    puts(ready ? "Pre-console device PASS | Y: replay" : "Pre-console device FAIL | Y: replay");
#else
    printf("Graphics: not enabled (WITH_DRAKO3D=1)\n");
#endif
#ifdef PS3NX2_UAM2
    printf("Shaders: UAM2 runtime; L: compile synthetic compute shader\n");
#else
    printf("Shaders: not enabled (WITH_UAM2=1)\n");
#endif
    printf("No PS3 game execution or RSX renderer yet.\n\n");
    printf("A: execute synthetic PowerPC program\nX: load and interpret synthetic ELF\nB: test host runtime capabilities\n+ : return to hbmenu\n\n");
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;
        if (down & HidNpadButton_A) {
#ifdef PS3NX2_RPCS3
            printf("RPCS3 opcode encoder: %s\n",
                   rpcs3_ppu_encoding_selftest() ? "PASS" : "FAIL");
#endif
            printf("PPU test (expected result 42): %s\n", ppu_selftest() ? "PASS" : "FAIL");
        }
#ifdef PS3NX2_DRAKO3D
        if (down & HidNpadButton_Y) {
            for (unsigned i = 0; i < used; ++i) puts(history[i]);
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
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
