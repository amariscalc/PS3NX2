// SPDX-License-Identifier: MIT
// Each submitted page remains owned by audout until that same handle returns.
enum { AUDIO_PAGES=8 };
static _Alignas(4096) int16_t samples[AUDIO_PAGES][2048];
static AudioOutBuffer output[AUDIO_PAGES];
static unsigned pending,audio_pages=AUDIO_PAGES; // latency: pages in flight
static int audio_started;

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
    }
    if ((unsigned)__builtin_popcount(pending)>=audio_pages && !release_audio_page()) {
        finish_audio(0);
        return 0;
    }
    unsigned i=0;
    while (pending&(1u<<i)) ++i;
    memcpy(samples[i],pcm,1024);
    output[i]=(AudioOutBuffer){.buffer=samples[i],.buffer_size=sizeof samples[i],.data_size=1024};
    if (R_FAILED(audoutAppendAudioOutBuffer(output+i))) {
        finish_audio(0);
        return 0;
    }
    pending|=1u<<i;
    return 1;
}
