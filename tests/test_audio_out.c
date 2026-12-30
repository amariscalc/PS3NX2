// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef uint32_t u32;
typedef struct { void *buffer; uint64_t buffer_size,data_size; } AudioOutBuffer;
#define R_FAILED(x) ((x)!=0)
static AudioOutBuffer *queue[8];
static int16_t saved[8];
static unsigned n,waits,exits,fault;
static int audoutInitialize(void) { return fault==1; }
static int audoutStartAudioOut(void) { return fault==2; }
static void audoutExit(void) { ++exits; n=0; }
static void audoutStopAudioOut(void) {}
static int audoutAppendAudioOutBuffer(AudioOutBuffer *b) {
    assert(!((uintptr_t)b->buffer&4095) && b->buffer_size==4096 && b->data_size>=4*252 && b->data_size<=4*260);
    for (unsigned i=0;i<n;i++) assert(queue[i]!=b);
    if (fault==3) return 1;
    assert(n<8);
    saved[n]=((int16_t *)b->buffer)[400];
    queue[n++]=b;
    return 0;
}
static int audoutWaitPlayFinish(AudioOutBuffer **b,u32 *count,uint64_t timeout) {
    assert(timeout && n);
    ++waits;
    if (fault==4) return 1;
    // Return pages in reverse order to detect assumptions about FIFO ownership.
    *b=queue[--n];
    assert(saved[n]==((int16_t *)(*b)->buffer)[400]);
    if (fault==5) *b=NULL;
    *count=1;
    return 0;
}
#define R_SUCCEEDED(x) ((x)==0)
static int audoutGetReleasedAudioOutBuffer(AudioOutBuffer **b,u32 *count) { *b=NULL; *count=0; return 0; } // this device finishes nothing on its own
#include "../source/audio_sink.c"
#include "../source/audio_out.inc"
int main(void) {
    int16_t pcm[512]={0};
    for (unsigned i=0;i<128;i++) {
        for (unsigned k=0;k<512;k++) pcm[k]=(int16_t)(i*9);
        assert(play_guest(NULL,pcm));
        if (i<8) assert(!waits);
    }
    assert(n==8 && waits==120);
    finish_audio(1);
    assert(!pending && !n && waits==128 && exits==1);
    for (fault=1;fault<=5;fault++) {
        if (fault>3) for (unsigned j=0;j<8;j++) assert(play_guest(NULL,pcm));
        assert(!play_guest(NULL,pcm) && !pending && !audio_started && !n);
    }
    fault=0;
    assert(play_guest(NULL,pcm));
    finish_audio(0);
    assert(!n && !pending);
    puts("PASS: audout page ownership, backpressure, drain, cancellation and recovery (mock)");
}
