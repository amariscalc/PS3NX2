// SPDX-License-Identifier: MIT
#include "pace.h"
const unsigned pace_scales[PACE_LEVELS]={50,58,67,75,88,100,125,150};
void pace_start(Pace *p,double budget,unsigned least,unsigned most) {
    *p=(Pace){.budget=budget};
    for (unsigned i=0;i<PACE_LEVELS;i++) { if (pace_scales[i]<=least) p->least=i; if (pace_scales[i]<=most) p->most=i; }
    if (p->least>p->most) p->least=p->most;
    p->level=p->most;
}
unsigned pace_percent(const Pace *p) { return pace_scales[p->level]; }
int pace_frame(Pace *p,double ms) {
    p->average=p->average?p->average+(ms-p->average)*.15:ms;
    if (p->wait) { --p->wait; return 0; }
    double up=1;
    if (p->level<p->most) { up=(double)pace_scales[p->level+1]/pace_scales[p->level]; up*=up; } // cost of the next level if it all were pixels
    p->slow=ms>p->budget?p->slow+1:p->slow?p->slow-1:0;
    p->calm=p->average*up<p->budget*.92?p->calm+1:0;
    int step=p->slow>=6 && p->level>p->least?-1:p->calm>=120 && p->level<p->most?1:0;
    if (!step) return 0;
    p->level=(unsigned)((int)p->level+step);
    p->slow=p->calm=0; p->wait=step<0?20:60; p->average=0; ++p->changes;
    return 1;
}
