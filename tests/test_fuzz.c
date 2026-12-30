// SPDX-License-Identifier: MIT
// Damaged input. Every format that comes from outside is mutated and handed to its
// reader; built with AddressSanitizer this must neither crash nor run away.
#include "catalog.h"
#include "guest.h"
#include "image_decode.h"
#include "library.h"
#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t seed=0x9e3779b97f4a7c15u;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>7; seed^=seed<<17; return (uint32_t)(seed>>16); }
static uint8_t *load(const char *path,size_t *n) { FILE *f=fopen(path,"rb"); if (!f) return NULL; fseek(f,0,SEEK_END); long k=ftell(f); rewind(f); uint8_t *p=malloc((size_t)k+1); *n=fread(p,1,(size_t)k,f); fclose(f); return p; }
static void damage(uint8_t *p,size_t *n) {
    static const uint32_t odd[]={0,1,0x7fffffff,0x80000000u,0xffffffffu,0x10000,0xfffffff0u,64};
    unsigned times=1+rnd()%6;
    if (rnd()%12==0) *n=rnd()%(*n+1);
    while (times-- && *n>8) {
        size_t head=rnd()%3?(*n<4096?*n:4096):*n,at=rnd()%(head-7);
        switch (rnd()%4) {
        case 0: p[at]^=(uint8_t)(1u<<rnd()%8); break;
        case 1: p[at]=(uint8_t)rnd(); break;
        case 2: { uint32_t v=__builtin_bswap32(odd[rnd()%8]); memcpy(p+(at&~(size_t)3),&v,4); break; }
        default: { size_t len=1+rnd()%32,from=rnd()%(*n-7); if (at+len<=*n && from+len<=*n) memmove(p+at,p+from,len); }
        }
    }
}
static unsigned frames;
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) { (void)u; volatile uint8_t x=p[(size_t)(h-1)*pitch+w*4-1]; (void)x; return ++frames<4; }
int main(int argc,char **argv) {
    unsigned rounds=getenv("ROUNDS")?(unsigned)atoi(getenv("ROUNDS")):40,runs=0;
    const char *dir=argc>1?argv[1]:"/tmp"; char path[600];
    static GuestReport r; static Title t;
    for (int i=2;i<argc;i++) {
        size_t n; uint8_t *good=load(argv[i],&n);
        if (!good) continue;
        const char *dot=strrchr(argv[i],'.');
        for (unsigned k=0;k<rounds;k++) {
            uint8_t *p=malloc(n+1); size_t m=n;
            memcpy(p,good,n); damage(p,&m);
            if (!strcasecmp(dot,".elf") || !strcasecmp(dot,".iso")) {
                snprintf(path,sizeof path,"%s/fuzz%s",dir,dot);
                FILE *f=fopen(path,"wb"); fwrite(p,1,m,f); fclose(f);
                if (!strcasecmp(dot,".elf")) { frames=0; GuestIO io={.present=present,.budget=300000,.storage=dir,.spu_workers=k%3==1,.rsx_thread=k%3==2}; guest_run_io(path,NULL,&r,&io); }
                else { memset(&t,0,sizeof t); catalog_iso(&t,path); }
            } else if (!strcasecmp(dot,".sfo")) { memset(&t,0,sizeof t); parse_sfo(&t,p,m); }
            else { ImageInfo info; unsigned w,h; if (image_info(p,m,&info) && (uint64_t)info.width*info.height<1u<<22) image_free(image_decode(p,m,&w,&h)); }
            free(p); ++runs;
        }
        free(good);
    }
    for (unsigned k=0;k<rounds*20;k++) { // text files
        snprintf(path,sizeof path,"%s/fuzz.ini",dir);
        FILE *f=fopen(path,"wb"); unsigned n=rnd()%400; static const char words[]="volume=9\nspu=1\nmode=\nbutton3=11\nruns=99999999999999\n=\n\n"; while (n--) fputc(rnd()%3?words[rnd()%(sizeof words-1)]:(int)(rnd()&255),f); fclose(f);
        Settings s; settings_defaults(&s); settings_load(&s,path);
        for (unsigned i=0;i<SET_COUNT;i++) if (s.value[i]>=setting_info[i].count) return 1;
        ++runs;
    }
    printf("PASS: %u damaged programs, images, parameter files and settings\n",runs);
}
