// SPDX-License-Identifier: MIT
// Each submitted page remains owned by audout until that same handle returns.
enum { AUDIO_PAGES=8 };
static _Alignas(4096) int16_t samples[AUDIO_PAGES][2048];
static AudioOutBuffer output[AUDIO_PAGES];
static unsigned pending,audio_pages=AUDIO_PAGES; // latency: pages in flight
static int audio_started;

static AudioSink sink;
static int release_audio_page(void) {
    AudioOutBuffer *released=NULL;
    u32 count=0;
    if (R_FAILED(audoutWaitPlayFinish(&released,&count,250000000)) || count!=1) return 0;
    for (unsigned i=0;i<AUDIO_PAGES;i++) {
        if (released==output+i && (pending&(1u<<i))) {
            pending&=~(1u<<i);
            return 1;
        }
    }
    return 0;
}
static void finish_audio(int drain) {
    if (!audio_started) return;
    while (drain && pending && release_audio_page()) {}
    audoutStopAudioOut();
    audoutExit();
    audio_started=0;
    pending=0;
}
static int play_guest(void *unused,const int16_t *pcm) {
    (void)unused;
    if (!audio_started) {
        if (R_FAILED(audoutInitialize())) return 0;
        if (R_FAILED(audoutStartAudioOut())) { audoutExit(); return 0; }
        audio_started=1;
        audio_sink_reset(&sink);
    }
    AudioOutBuffer *done=NULL; u32 count=0; // what the device has finished
    while (pending && R_SUCCEEDED(audoutGetReleasedAudioOutBuffer(&done,&count)) && count) for (unsigned i=0;i<AUDIO_PAGES;i++) if (done==output+i) pending&=~(1u<<i);
    if ((unsigned)__builtin_popcount(pending)>=audio_pages && !release_audio_page()) {
        finish_audio(0);
        return 0;
    }
    unsigned i=0;
    while (pending&(1u<<i)) ++i;
    unsigned waiting=0,target=audio_pages>2?audio_pages/2:1;
    for (unsigned k=0;k<AUDIO_PAGES;k++) if (pending>>k&1) waiting+=(unsigned)output[k].data_size/4;
    unsigned n=audio_sink_block(&sink,pcm,samples[i],waiting,target*SINK_BLOCK);
    output[i]=(AudioOutBuffer){.buffer=samples[i],.buffer_size=sizeof samples[i],.data_size=4*n};
    if (R_FAILED(audoutAppendAudioOutBuffer(output+i))) {
        finish_audio(0);
        return 0;
    }
    pending|=1u<<i;
    return 1;
}
