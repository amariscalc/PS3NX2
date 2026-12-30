// SPDX-License-Identifier: MIT
// Renders one frame of the interface as raw RGBA:  preview <seconds> <tab> [library] [guest to run first]
#include "aurora.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv){
    static Aurora ui={.titles={{.title="BOOT.ELF",.runnable=1},{.title="CDEMO.ELF",.runnable=1},{.title="MEMORY.ELF",.runnable=1}},.count=3,
        .result={"Biblioteca lista","Selecciona un título con la cruceta.",""},.gpu="0.5.0 PASS"};
    static GuestReport report;
    settings_defaults(&ui.global); settings_defaults(&ui.own);
    if(argc>3 && argv[3][0]) ui.count=catalog_scan(ui.titles,argv[3]);
    if(argc>4) { GuestIO io={.unbounded=1,.budget=400000000}; ui.last_error=guest_run_io(argv[4],NULL,&report,&io); ui.last=&report; ui.last_title=strrchr(argv[4],'/')+1; for (unsigned i=0;i<ui.count;i++) { ui.record[i]=(Record){.stage=(uint8_t)(i%7),.runs=i,.last_run=1767000000,.seconds=4000*i,.favorite=i==2}; }
        for (unsigned i=0;i<400;i++) { PerfSample s={.fps=58+(float)(i%5),.worst=16+(float)(i*37%23)/2,.ppu=180+(float)(i%40),.spu=90+(float)(i%25)*2,.rsx=40+(float)(i%30),.memory=120+(float)i/10}; perf_add(&ui.perf,&s); } ui.save_folders=2; ui.save_bytes=123456; }
    if(!aurora_init())return 1;
    unsigned tab=argc>2?(unsigned)atoi(argv[2]):0;
    ui.tab=tab%10%TABS; ui.item[ui.tab]=tab/10%10; ui.list=tab>=100;
    // Every place on the screen can be touched without leaving the lists.
    Aurora *probe=malloc(sizeof *probe);
    for (int y=0;y<720;y+=7) for (int x=0;x<1280;x+=11) { *probe=ui; int k=aurora_touch(probe,x,y); if (k<0 || k>4 || (aurora_items(probe) && probe->item[probe->tab]>=aurora_items(probe) && probe->tab==ui.tab)) return 2; }
    free(probe);
    const uint32_t *p=aurora_render(&ui,argc>1?atof(argv[1]):4);
    if(argc>5) { static uint32_t copy[AURORA_W*AURORA_H]; memcpy(copy,p,sizeof copy); const char *const lines[]={"59.9 FPS   16.7 ms","PPU 212.4 MIPS   96 % ARM64","SPU 88.1 MIPS   70 % ARM64","Drako3D   412 dibujos","218 MiB   Audio 5 bloques"}; int size[2]; aurora_performance(copy,lines,5,&ui.perf,size); size_t m=fwrite(copy,4,AURORA_W*AURORA_H,stdout); return m!=AURORA_W*AURORA_H; }
    size_t n=fwrite(p,4,AURORA_W*AURORA_H,stdout);
    aurora_free();
    return n!=AURORA_W*AURORA_H;
}
