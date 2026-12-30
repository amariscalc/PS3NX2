// SPDX-License-Identifier: MIT
// Options of the emulator: one file for all titles, one per title that wins over it.
#pragma once
#include <stddef.h>
#include <stdint.h>
enum { SET_PROFILE, SET_PPU, SET_SPU, SET_THREADS, SET_GRAPHICS, SET_PRESENT, SET_BUFFERS, SET_RESOLUTION, SET_DYNAMIC, SET_FILTER, SET_SHARPNESS, SET_VRAM, SET_VOLUME, SET_LATENCY, SET_DEADZONE, SET_RUMBLE, SET_LAYOUT, SET_OVERLAY, SET_MODULES, SET_WATCHDOG, SET_LOG, SET_LANES, SET_NETWORK, SET_COUNT };
typedef struct { uint8_t value[SET_COUNT]; uint8_t map[12]; } Settings; // map: source button of each PS3 button
typedef struct { const char *key,*label,*help; unsigned count; const char *const *names; const uint16_t *numbers; unsigned standard; } SettingInfo;
extern const SettingInfo setting_info[SET_COUNT];
void settings_defaults(Settings *);
int settings_load(Settings *,const char *path);        // keys that are absent keep their value. 0 when there is no file
int settings_save(const Settings *,const Settings *base,const char *path); // with a base only the differences are written
void settings_step(Settings *,unsigned which,int by);  // a profile sets several options together
unsigned settings_number(const Settings *,unsigned which);
const char *settings_name(const Settings *,unsigned which);
void settings_text(const Settings *,char *out,size_t size); // one line, for reports
extern const char *const setting_buttons[12];
// Host threads for the choice: SPU workers and whether the RSX and audio get threads of their own.
unsigned settings_workers(const Settings *,unsigned cores);
unsigned settings_lanes(const Settings *,unsigned cores); // host threads for guest PPU threads besides the first
