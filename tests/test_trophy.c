// SPDX-License-Identifier: MIT
// Damaged trophy packs and configurations: test_trophy <pack.trp>
#include "trophy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t seed=2463534242u;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; return seed; }
int main(int argc,char **argv) {
    static TrophySet a,b; static TrophyFile file[32]; uint8_t record[TROPHY_RECORD];
    FILE *f=argc>1?fopen(argv[1],"rb"):NULL; assert(f);
    static uint8_t raw[1<<20]; size_t n=fread(raw,1,sizeof raw,f); fclose(f);
    int k=trophy_files(raw,n,file,32); assert(k==9 && !strcmp(file[0].name,"TROPCONF.SFM"));
    assert(trophy_parse(&a,(const char*)raw+file[0].offset,file[0].size) && a.count==4 && a.item[1].platinum==0 && !strcmp(a.item[2].name,"Secreto & más"));
    a.unlocked[1]=5; assert(trophy_platinum(&a,1)==-1); a.unlocked[2]=6; assert(trophy_platinum(&a,2)==0 && trophy_platinum(&a,3)==-1);
    trophy_save(&a,record); b=a; memset(b.unlocked,0,sizeof b.unlocked); assert(trophy_load(&b,record,sizeof record) && !memcmp(a.unlocked,b.unlocked,sizeof a.unlocked));
    unsigned taken=0,parsed=0;
    for (unsigned round=0;round<60000;round++) {
        size_t size=rnd()%4?n:rnd()%n; uint8_t *copy=malloc(size?size:1); memcpy(copy,raw,size); // exact size: reads past the end are caught
        for (unsigned m=rnd()%6;m && size;m--) copy[rnd()%(rnd()%2?size:size<700?size:700)]=(uint8_t)rnd();
        int c=trophy_files(copy,size,file,32); taken+=c>0;
        for (int i=0;i<c;i++) { char *x=malloc(file[i].size?file[i].size:1); memcpy(x,copy+file[i].offset,file[i].size); for (unsigned m=rnd()%4;m && file[i].size;m--) x[rnd()%file[i].size]="<>\"= &/tp0"[rnd()%10]; memset(&b,0,sizeof b); parsed+=(unsigned)trophy_parse(&b,x,file[i].size); free(x); }
        free(copy);
    }
    printf("PASS: 60000 damaged trophy packs, %u opened, %u configurations read\n",taken,parsed);
    return 0;
}
