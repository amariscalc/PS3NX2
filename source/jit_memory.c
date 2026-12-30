// SPDX-License-Identifier: MIT
// Dual mapped code memory: libounce Jit objects on the console, memfd on Linux.
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "jit_memory.h"
#include <stdlib.h>
#include <string.h>
#if defined(__SWITCH__) && defined(__aarch64__)
#include <switch.h>
#define JIT_NX 1
#ifdef PS3NX2_KAIHEN
#include <kaihen.h>
#endif
#elif defined(__linux__) && defined(__aarch64__)
#include <sys/mman.h>
#include <unistd.h>
#define JIT_LINUX 1
#endif

int code_supported(void) {
#if defined(JIT_NX) || defined(JIT_LINUX)
    return 1;
#else
    return 0;
#endif
}
#ifdef JIT_NX
static int failed(CodeBuffer *b,const char *what,Result rc) { b->failure=what; b->result=rc; return 0; }
static int transition(CodeBuffer *b) {
    Result rc=jitTransitionToExecutable(b->platform);
    return R_FAILED(rc)?failed(b,"jitTransitionToExecutable",rc):1;
}
int code_writable(CodeBuffer *b) {
    Jit *page=b->platform;
    // Only the unmapping backend hides code while it is written.
    if (page->rw_addr!=page->src_addr) return 1;
    Result rc=jitTransitionToWritable(page);
    return R_FAILED(rc)?failed(b,"jitTransitionToWritable",rc):1;
}
int code_publish(CodeBuffer *b,size_t first,size_t count) {
    Jit *page=b->platform;
    if (!page->is_executable) return transition(b); // first block, or the unmapping backend
    if (page->type==JitType_CodeMemory) {
        armDCacheFlush(b->rw+first,count*4);
        armICacheInvalidate(b->rx+first*4,count*4);
        return 1;
    }
#ifdef PS3NX2_KAIHEN
    // Persistent alias: send only the new bytes instead of the whole buffer.
    KaihenJitRange range={first*4,count*4};
    Result rc=kaihenJitPublishRanges(page,&range,1);
    return R_FAILED(rc)?failed(b,"kaihenJitPublishRanges",rc):1;
#else
    Result rc=jitTransitionToWritable(page);
    return R_FAILED(rc)?failed(b,"jitTransitionToWritable",rc):transition(b);
#endif
}
void code_create(CodeBuffer *b,size_t bytes) {
    *b=(CodeBuffer){.size=bytes/4};
    Jit *page=calloc(1,sizeof *page);
    if (!page) { b->failure="memory"; return; }
    Result rc=jitCreate(page,bytes);
    if (R_FAILED(rc)) {
        free(page);
        failed(b,rc==MAKERESULT(Module_Libnx,LibnxError_JitUnavailable)?"jitCreate/JitUnavailable":"jitCreate",rc);
        return;
    }
    b->platform=page;
    rc=jitTransitionToWritable(page);
    if (R_FAILED(rc)) { failed(b,"jitTransitionToWritable",rc); return; }
    b->rw=jitGetRwAddr(page);
    b->rx=jitGetRxAddr(page);
}
// Writing hides the code when the buffer has no second address.
int code_shareable(const CodeBuffer *b) { const Jit *page=b->platform; return page && page->rw_addr!=page->src_addr; }
void code_destroy(CodeBuffer *b) {
    if (b->platform) { jitClose(b->platform); free(b->platform); }
    *b=(CodeBuffer){0};
}
#elif defined(JIT_LINUX)
int code_shareable(const CodeBuffer *b) { (void)b; return 1; }
int code_writable(CodeBuffer *b) { (void)b; return 1; }
int code_publish(CodeBuffer *b,size_t first,size_t count) {
    __builtin___clear_cache((char*)(b->rx+4*first),(char*)(b->rx+4*(first+count)));
    return 1;
}
void code_create(CodeBuffer *b,size_t bytes) {
    *b=(CodeBuffer){.size=bytes/4};
    // Two views, as on the console: writes never go through the executable one.
    int fd=memfd_create("jit",0);
    if (fd<0 || ftruncate(fd,(off_t)bytes)) { b->failure="memfd"; if (fd>=0) close(fd); return; }
    void *rw=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    void *rx=mmap(NULL,bytes,PROT_READ|PROT_EXEC,MAP_SHARED,fd,0);
    close(fd);
    if (rw!=MAP_FAILED) b->rw=rw;
    if (rx!=MAP_FAILED) b->rx=rx;
    if (rw==MAP_FAILED || rx==MAP_FAILED) b->failure="mmap";
}
void code_destroy(CodeBuffer *b) {
    if (b->rw) munmap(b->rw,4*b->size);
    if (b->rx) munmap(b->rx,4*b->size);
    *b=(CodeBuffer){0};
}
#else
int code_shareable(const CodeBuffer *b) { (void)b; return 0; }
int code_writable(CodeBuffer *b) { (void)b; return 0; }
int code_publish(CodeBuffer *b,size_t first,size_t count) { (void)b; (void)first; (void)count; return 0; }
void code_create(CodeBuffer *b,size_t bytes) { *b=(CodeBuffer){.size=bytes/4,.failure="unsupported host"}; }
void code_destroy(CodeBuffer *b) { (void)b; }
#endif
