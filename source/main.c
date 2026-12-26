// SPDX-License-Identifier: MIT
#include <switch.h>
#include <stdio.h>
#include "ppu.h"
#include "elf64.h"
#include "platform_probe.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    printf("PS3NX2 0.1.3 - runtime diagnostics\n");
    printf("Author: @amariscalc\nArchitecture: AArch64 / libounce\n");
    printf("Experimental test only - no RPCS3 integration yet.\n\n");
    printf("A: execute synthetic PowerPC program\nX: load and interpret synthetic ELF\nB: test host runtime capabilities\n+ : return to hbmenu\n\n");
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;
        if (down & HidNpadButton_A)
            printf("PPU test (expected result 42): %s\n", ppu_selftest() ? "PASS" : "FAIL");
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
