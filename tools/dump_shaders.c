// SPDX-License-Identifier: MIT
// Runs guest programs on a device that only records, and writes the SPIR-V the
// console would ask for:  dump_shaders <out dir> <frames> <program> ...
#include "gpu.h"
#include "guest.h"
#include "rsx_spirv.h"
#include <stdio.h>
#include <stdlib.h>
#include "upscale_spv.inc" // the scaler's own programs, with the bindings of UAM2
struct GpuImage { size_t bytes; };
struct GpuProgram { int unused; };
static const char *folder; static unsigned written,frames,most;
static GpuImage *image(GpuDevice *d,const GpuImageInfo *i) { (void)d; GpuImage *m=calloc(1,sizeof *m); m->bytes=(size_t)i->width*i->height*4; return m; }
static void image_free(GpuDevice *d,GpuImage *m) { (void)d; free(m); }
static int upload(GpuDevice *d,GpuImage *m,unsigned l,unsigned s,const void *p,size_t n) { (void)d; (void)m; (void)l; (void)s; (void)p; (void)n; return 1; }
static int download(GpuDevice *d,GpuImage *m,void *p,size_t n) { (void)d; (void)m; for (size_t i=0;i<n;i++) ((uint8_t*)p)[i]=0; return 1; }
static GpuProgram *program(GpuDevice *d,int fragment,const uint32_t *w,size_t n,const char **error) {
    (void)d; (void)error;
    char path[512];
    snprintf(path,sizeof path,"%s/%016llx.%s.spv",folder,(unsigned long long)rsx_spirv_key(w,n,fragment),fragment?"frag":"vert");
    FILE *f=fopen(path,"wb");
    if (!f || fwrite(w,4,n,f)!=n || fclose(f)) { perror(path); exit(1); }
    ++written;
    return calloc(1,sizeof(GpuProgram));
}
static void program_free(GpuDevice *d,GpuProgram *p) { (void)d; free(p); }
static int clear(GpuDevice *d,GpuImage *m,const unsigned b[4],unsigned k,const float c[4],uint32_t z,unsigned s) { (void)d; (void)m; (void)b; (void)k; (void)c; (void)z; (void)s; return 1; }
static int draw(GpuDevice *d,const GpuDraw *x) { (void)d; (void)x; return 1; }
static int finish(GpuDevice *d,uint64_t *s) { (void)d; (void)s; return 1; }
static void destroy(GpuDevice *d) { (void)d; }
static GpuDevice recorder={"recorder",0,image,image_free,upload,download,program,program_free,clear,draw,finish,.destroy=destroy};
static GpuDevice *create(void) { return &recorder; }
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) { (void)u; (void)p; (void)w; (void)h; (void)pitch; return ++frames<most; }
int main(int argc,char **argv) {
    if (argc<4) return 1;
    folder=argv[1]; most=(unsigned)atoi(argv[2]);
    const char *none=NULL;
    program(NULL,0,upscale_spv_2,sizeof upscale_spv_2/4,&none); program(NULL,1,easu_spv_0,sizeof easu_spv_0/4,&none); program(NULL,1,rcas_spv_0,sizeof rcas_spv_0/4,&none);
    for (int i=3;i<argc;i++) {
        static GuestReport r;
        GuestIO io={.present=present,.unbounded=1,.budget=2000000000,.gpu=create,.storage="/tmp"};
        frames=0;
        const char *error=guest_run_io(argv[i],NULL,&r,&io);
        if (error || (!r.exited && !r.cancelled)) { fprintf(stderr,"%s: %s %s\n",argv[i],error?error:ppu_status(r.status),r.rsx_error); return 1; }
    }
    printf("%u shader modules\n",written);
    return 0;
}
