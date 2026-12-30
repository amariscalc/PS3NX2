// SPDX-License-Identifier: MIT
// Chooses the internal resolution from measured frame times. It goes down after a few
// slow frames, up only after a long calm stretch, and waits between changes.
#pragma once
typedef struct { unsigned level,least,most,slow,calm,wait,changes; double budget,average; } Pace; // budget: milliseconds per frame
enum { PACE_LEVELS=8 };
extern const unsigned pace_scales[PACE_LEVELS]; // percent of 720p
void pace_start(Pace *,double budget_ms,unsigned least_percent,unsigned most_percent);
int pace_frame(Pace *,double busy_ms);          // time the frame needed without waiting for the display. 1 when the level changed
unsigned pace_percent(const Pace *);
