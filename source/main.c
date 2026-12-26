// SPDX-License-Identifier: MIT
#include <switch.h>
#include <stdio.h>
#include "ppu.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    printf("PS3NX2 0.1.1 - PPU interpreter preview\n");
    printf("Author: @amariscalc\nArchitecture: AArch64 / libounce\n");
    printf("Experimental test only - no RPCS3 integration yet.\n\n");
    printf("A: execute synthetic PowerPC program\n+ : return to hbmenu\n\n");
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;
        if (down & HidNpadButton_A)
            printf("PPU test (expected result 42): %s\n", ppu_selftest() ? "PASS" : "FAIL");
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
