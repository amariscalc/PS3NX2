// SPDX-License-Identifier: MIT
#include "audio_sink.h"
#include <math.h>
#include <string.h>
void audio_sink_reset(AudioSink *s) { *s=(AudioSink){.rate=1,.lowest=1,.highest=1}; }
unsigned audio_sink_block(AudioSink *s,const int16_t in[2*SINK_BLOCK],int16_t out[2*SINK_MOST],unsigned queued,unsigned target) {
    if (s->rate==0) audio_sink_reset(s);
    if (!s->started || !queued) { // first block, or the device ran dry
        if (s->started) ++s->gaps;
        s->started=1; s->fade=SINK_BLOCK;
        memset(s->history,0,sizeof s->history);
        s->phase=0; s->rate=1;
    } else {
        double error=target?((double)queued-target)/target:0;
        if (error>1) error=1;
        if (fabs(error)<.15) error=0;             // jitter of one block is not drift
        s->rate+=(1+.005*error-s->rate)/32;
        if (fabs(s->rate-1)<2e-6) s->rate=1;
    }
    if (s->rate<s->lowest) s->lowest=s->rate;
    if (s->rate>s->highest) s->highest=s->rate;
    // Catmull-Rom over history and block. One frame of delay keeps the last neighbour known.
    int16_t line[SINK_BLOCK+3][2];
    memcpy(line,s->history,sizeof s->history);
    memcpy(line+3,in,2*SINK_BLOCK*sizeof *in);
    unsigned n=0;
    double at=s->phase;
    for (;at<SINK_BLOCK && n<SINK_MOST;at+=s->rate,n++) {
        unsigned i=(unsigned)at;
        double t=at-i;
        for (unsigned k=0;k<2;k++) {
            double a=line[i][k],b=line[i+1][k],c=line[i+2][k],d=i+3<SINK_BLOCK+3?line[i+3][k]:c;
            double v=t==0?b:b+.5*t*(c-a+t*(2*a-5*b+4*c-d+t*(3*(b-c)+d-a)));
            if (s->fade) v*=1-(double)s->fade/SINK_BLOCK;
            v=v>32767?32767:v<-32768?-32768:v;
            out[2*n+k]=(int16_t)lrint(v);
        }
        if (s->fade) --s->fade;
    }
    s->phase=at-SINK_BLOCK;
    memcpy(s->history,line+SINK_BLOCK,sizeof s->history);
    ++s->blocks;
    return n;
}
