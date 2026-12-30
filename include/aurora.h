// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include "catalog.h"
#include "guest.h"
#include "settings.h"
enum { AURORA_W=1920, AURORA_H=1080 };
enum { TAB_GAMES, TAB_DEMOS, TAB_SETTINGS, TAB_REPORT, TAB_TESTS, TAB_CREDITS, TABS };
enum { REPORT_PAGES=6, TESTS=6 };
typedef struct {
    Title titles[CATALOG_MAX];
    uint8_t stage[CATALOG_MAX];     // ReportStage + 1 of the last run, zero when never run
    unsigned count,tab,item[TABS];
    int list;                       // rows instead of covers
    int editing;                    // title whose own settings are open, plus one
    Settings global,own;
    const GuestReport *last;
    const char *last_error,*last_title;
    char result[3][192];
    char gpu[96];
} Aurora;
int aurora_init(void);
void aurora_free(void);
const uint32_t *aurora_render(const Aurora *ui, double elapsed);
// Titles shown by a tab, as indices into titles.
unsigned aurora_titles(const Aurora *ui,unsigned tab,unsigned out[CATALOG_MAX]);
int aurora_selected(const Aurora *ui);  // title index, or -1
unsigned aurora_items(const Aurora *ui); // things the cursor walks over
// What a touch at 1280 x 720 coordinates means: 0 nothing, 1 moved the cursor, 2 activates it, 3 and 4 previous and next value.
int aurora_touch(Aurora *ui,int x,int y);
// Text over a running title. pixels is AURORA_W by AURORA_H.
void aurora_overlay(uint32_t *pixels,const char *const *lines,unsigned count);
extern const char *const aurora_tests[TESTS];
