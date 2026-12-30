// SPDX-License-Identifier: MIT
// A device whose clock is off by a known amount: the queue has to settle and the
// signal has to stay a clean sine.
#include "audio_sink.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int device(double skew) { // skew: device speed relative to the title
    AudioSink s; audio_sink_reset(&s);
    double queue=0,low=1e9,high=0,worst=0; double phase=0; int16_t last[2]={0,0};
    const double step=2*3.14159265358979*440/48000;
    for (unsigned b=0;b<40000;b++) {
        int16_t in[2*SINK_BLOCK],out[2*SINK_MOST];
        for (unsigned i=0;i<SINK_BLOCK;i++) { in[2*i]=(int16_t)lrint(20000*sin(phase)); in[2*i+1]=(int16_t)-in[2*i]; phase+=step; }
        unsigned n=audio_sink_block(&s,in,out,b<4?(unsigned)queue+1:(unsigned)queue,1024);
        for (unsigned i=0;i<n;i++) { if (b>8) { double j=fabs((double)out[2*i]-last[0]); if (j>worst) worst=j; } last[0]=out[2*i]; if (abs(out[2*i]+out[2*i+1])>1) return 0; }
        queue+=n;
        if (b>=4) queue-=SINK_BLOCK*skew;     // starts to play with four blocks queued
        if (queue<0) queue=0;
        if (b>20000) { if (queue<low) low=queue; if (queue>high) high=queue; }
    }
    printf("      device at %.3f %%: queue %.0f to %.0f frames, rate %.5f to %.5f, largest step %.0f, %u gaps\n",100*skew,low,high,s.lowest,s.highest,worst,(unsigned)s.gaps);
    // The steepest step of the sine is 20000*step; a click would exceed it.
    return s.gaps==0 && low>256 && high<2048 && worst<20000*step*1.02+2;
}
int main(void) {
    int ok=device(1) && device(1.003) && device(.997) && device(1.0002);
    // Unity rate is transparent apart from one frame of delay after the fade.
    AudioSink s; audio_sink_reset(&s);
    int16_t in[512],out[2*SINK_MOST],prev[512]={0};
    unsigned seed=1;
    for (unsigned b=0;b<50 && ok;b++) {
        for (unsigned i=0;i<512;i++) { seed=seed*1664525+1013904223; in[i]=(int16_t)(seed>>16); }
        unsigned n=audio_sink_block(&s,in,out,1024,1024);
        if (n!=256) ok=0;
        if (b>1) for (unsigned i=0;i<256 && ok;i++) for (unsigned k=0;k<2;k++) { int want=i<2?prev[2*(254+i)+k]:in[2*(i-2)+k]; if (out[2*i+k]!=want) ok=0; }
        memcpy(prev,in,sizeof prev);
    }
    // Starvation is counted and fades in
    unsigned n=audio_sink_block(&s,in,out,0,1024);
    ok=ok && n && s.gaps==1 && !out[0] && !out[1];
    printf("%s: adaptive audio output\n",ok?"PASS":"FAIL");
    return !ok;
}
