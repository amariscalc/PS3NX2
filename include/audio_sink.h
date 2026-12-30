// SPDX-License-Identifier: MIT
// Between the 48 kHz blocks of the title and an output device with its own clock.
// The rate follows the fill level of the device within half a percent, which is
// inaudible, so the queue neither runs dry nor grows. Gaps fade instead of click.
#pragma once
#include <stdint.h>
enum { SINK_BLOCK=256, SINK_MOST=SINK_BLOCK+4 };
typedef struct {
    double phase,rate;          // position between input frames, input frames per output frame
    int16_t history[3][2];      // the last frames of the previous block
    int started,fade;
    unsigned volume;            // percent applied now, moves towards the wanted one without steps
    uint64_t blocks,gaps;
    double lowest,highest;      // rates used so far
} AudioSink;
void audio_sink_reset(AudioSink *);
// queued and target are frames waiting in the device. Returns the frames written.
unsigned audio_sink_block(AudioSink *,const int16_t in[2*SINK_BLOCK],int16_t out[2*SINK_MOST],unsigned queued,unsigned target);
