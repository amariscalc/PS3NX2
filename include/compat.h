// SPDX-License-Identifier: MIT
// Local compatibility database: one JSON line per title with what its last run showed. Entries can be exported to
// one file and entries of others can be read next to the own ones, which they never replace.
#pragma once
#include "library.h"
// The emulator reports at most COMPAT_INIT by itself. What a player sees has to be marked by a player.
typedef enum { COMPAT_DETECTED, COMPAT_LOADABLE, COMPAT_BOOT, COMPAT_INIT, COMPAT_INTRO, COMPAT_MENU, COMPAT_INGAME, COMPAT_PLAYABLE, COMPAT_STATES } CompatState;
extern const char *const compat_states[COMPAT_STATES];
typedef struct {
    char id[24],title[128],version[24],region[24],format[12],backend[24],result[96],missing[400],error[96],config[512],emulator[24],commit[24];
    CompatState state; int by_player; // state comes from a mark of the player
    double fps; uint64_t peak_memory,seconds,date; unsigned frames,runs;
} CompatEntry;
CompatState compat_state(const Record *);
void compat_fill(CompatEntry *,const Title *,const Record *,const GuestReport *,const ReportContext *,const char *error,double seconds);
int compat_save(const char *root,const Title *,const CompatEntry *);
int compat_load(const char *root,const Title *,int other,CompatEntry *); // other: the entry that was imported
int compat_export(const char *root,const char *file);          // number of entries, or -1
int compat_import(const char *root,const char *file);
