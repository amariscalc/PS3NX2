#include "aurora.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv){
    static Aurora ui={.titles={{.title="BOOT.ELF",.runnable=1},{.title="CDEMO.ELF",.runnable=1},{.title="MEMORY.ELF",.runnable=1}},.count=3,
        .result={"Biblioteca lista","Selecciona un ejecutable con la cruceta.",""},.gpu="0.4.0 PASS"};
    if(argc>3) { ui.count=catalog_scan(ui.titles,argv[3]); ui.selected=ui.count?ui.count-1:0; }
    if(!aurora_init())return 1;
    if(argc>2) ui.tab=(unsigned)atoi(argv[2])%3;
    const uint32_t *p=aurora_render(&ui,argc>1?atof(argv[1]):4);
    size_t n=fwrite(p,4,AURORA_W*AURORA_H,stdout);
    aurora_free();
    return n!=AURORA_W*AURORA_H;
}
