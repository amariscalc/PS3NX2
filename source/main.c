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
#endif
#ifdef PS3NX2_UAM2
#include "uam2_shader.h"
#endif

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    printf("PS3NX2 0.1.5 - upstream PPU lookup\n");
    printf("Author: @amariscalc\nArchitecture: AArch64 / libounce\n");
#ifdef PS3NX2_RPCS3
    printf("PPU fields and dispatch lookup: RPCS3\nExecution: experimental interpreter\n");
#else
    printf("PPU fields: local bootstrap (upstream disabled)\n");
#endif
#ifdef PS3NX2_DRAKO3D
    printf("Graphics: Drako3D transfer path; Y: GPU copy test\n");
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
        if (down & HidNpadButton_Y)
            printf("Drako3D GPU transfer/readback: %s\n",
                   drako_transfer_selftest() ? "PASS" : "FAIL");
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
