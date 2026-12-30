// SPDX-License-Identifier: MIT
#include "library.h"
#include "compat.h"
#include <sys/stat.h>
#include <assert.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
int main(int argc,char **argv) {
    char root[256],path[600],out[256];
    snprintf(root,sizeof root,"%s/library-XXXXXX",argc>1?argv[1]:"/tmp"); assert(mkdtemp(root)); strcat(root,"/");
    static Title t[4]; Record r[4]; unsigned at[CATALOG_MAX],n;
    strcpy(t[0].title,"Zeta"); strcpy(t[0].id,"BLUS30099"); strcpy(t[1].title,"alfa"); strcpy(t[1].id,"BLES00001"); strcpy(t[2].title,"Beta"); strcpy(t[2].path,"x/BETA DEMO.ELF"); strcpy(t[3].title,"Gamma"); strcpy(t[3].id,"BCJS30001");
    for (unsigned i=0;i<4;i++) assert(!record_load(r+i,root,t+i) && !strcmp(record_state(r+i),"Detectado"));
    assert(!strcmp(title_region(t),"América") && !strcmp(title_region(t+1),"Europa") && !*title_region(t+2) && !strcmp(title_region(t+3),"Japón"));
    { // shaders: only what waits is removed
        mkdir((snprintf(path,sizeof path,"%sshaders",root),path),0777); mkdir((snprintf(path,sizeof path,"%sshaders/pending",root),path),0777);
        const char *files[]={"shaders/1.dksh","shaders/2.dksh","shaders/pending/3.frag.spv","shaders/pending/note.txt"};
        for (unsigned i=0;i<4;i++) { snprintf(path,sizeof path,"%s%s",root,files[i]); FILE *f=fopen(path,"w"); fputs("12345",f); fclose(f); }
        ShaderStore a=shader_store(root,0),b=shader_store(root,1),c=shader_store(root,0); assert(a.ready==2 && a.pending==1 && a.bytes==15 && b.ready==2 && !b.pending && !c.pending && c.bytes==10);
    }
    n=library_order(t,r,4,SORT_NAME,0,"",at); assert(n==4 && at[0]==1 && at[1]==2 && at[2]==3 && at[3]==0);
    record_run(r,REPORT_DRAWS,"stopped",1000,60); r[0].mark=1; r[0].favorite=1; record_run(r+3,REPORT_LOADS,"missing import",2000,5);
    for (unsigned i=0;i<4;i++) assert(record_save(r+i,root,t+i));
    Record b; assert(record_load(&b,root,t) && b.mark==1 && b.favorite && b.runs==1 && b.last_run==1000 && b.seconds==60 && b.stage==REPORT_DRAWS+1 && !strcmp(b.outcome,"stopped"));
    assert(!strcmp(record_state(&b),"Menú (marcado)"));
    record_run(&b,REPORT_BOOTS,"crash",3000,1); assert(!b.mark && b.runs==2 && b.seconds==61); // the mark does not survive a regression
    n=library_order(t,r,4,SORT_RECENT,0,NULL,at); assert(n==4 && at[0]==0 && at[1]==3); // favorite first, then the newest
    n=library_order(t,r,4,SORT_NAME,1,"",at); assert(n==1 && !at[0]);
    n=library_order(t,r,4,SORT_NAME,0,"TA",at); assert(n==2);
    n=library_order(t,r,4,SORT_NAME,0,"bles",at); assert(n==1 && at[0]==1);
    // A file of alpha.16
    snprintf(path,sizeof path,"%sstatus/BLES00001.txt",root); FILE *f=fopen(path,"w"); fputs("4\nguest exited\nPS3NX2 0.5.0-alpha.16\n",f); fclose(f);
    assert(record_load(&b,root,t+1) && b.stage==4 && !b.runs && !strcmp(b.outcome,"guest exited"));
    // History wraps around and the export carries the files
    static GuestReport g; ReportContext x={"test","0000","Título","BLUS30099","boot","none"}; unsigned number=0;
    for (unsigned i=0;i<HISTORY_KEEP+3;i++) { g.steps=i; assert(history_add(root,&g,NULL,&x,&number) && number==i); }
    char line[64]; snprintf(path,sizeof path,"%shistory/run-02.txt",root); f=fopen(path,"r"); assert(f && fgets(line,64,f) && atoi(line+4)==HISTORY_KEEP+2); fclose(f);
    const char *files[]={"history/run-02.txt","history/run-02.json","missing.log"};
    assert(history_export(root,"BLUS30099-test",files,3,out)); f=fopen(out,"r"); assert(f); fseek(f,0,SEEK_END); assert(ftell(f)>2000); fclose(f);
    static PerfLog p; for (unsigned i=0;i<PERF_SAMPLES+10;i++) { PerfSample s={.fps=(float)i}; perf_add(&p,&s); }
    assert(perf_size(&p)==PERF_SAMPLES && perf_at(&p,0)->fps==10 && perf_at(&p,PERF_SAMPLES-1)->fps==PERF_SAMPLES+9);
    // Compatibility entries: written after a run, exported, read by another console, and honest about evidence
    static CompatEntry e,back; Record c={.stage=REPORT_DRAWS+1,.runs=2,.last_run=1000};
    assert(compat_state(&c)==COMPAT_INIT && compat_state(&(Record){.stage=REPORT_LOADS+1})==COMPAT_LOADABLE && compat_state(&(Record){0})==COMPAT_DETECTED);
    static GuestReport run; run.graphics="software"; run.frames=300; run.peak_bytes=1<<20; run.missing_count=1; run.missing[0]=(GuestMissing){.module="cellSpurs",.nid=0x12345678};
    compat_fill(&e,t+1,&c,&run,&x,NULL,10); snprintf(e.error,sizeof e.error,"a \"quote\" and \\");
    assert(e.fps==30 && !e.by_player && strstr(e.missing,"cellSpurs:12345678") && compat_save(root,t+1,&e) && compat_load(root,t+1,0,&back) && !memcmp(&e,&back,sizeof e));
    snprintf(path,sizeof path,"%scompat.jsonl",root); assert(compat_export(root,path)==1);
    char second[300]; snprintf(second,sizeof second,"%sother/",root); mkdir(second,0777);
    assert(compat_import(second,path)==1 && compat_load(second,t+1,1,&back) && back.frames==300 && !compat_load(second,t+1,0,&back) && compat_export(second,path)==0);
    f=fopen(path,"w"); fputs("{\"id\":\"BLUS30099\",\"title\":\"x\",\"state\":\"playable\",\"evidence\":\"emulator\"}\n{\"id\":\"../../x\",\"state\":\"boot\"}\nnoise\n{\"id\":\"BLUS30099\"\n",f); fclose(f);
    assert(compat_import(second,path)==0 && !compat_load(second,&(Title){.id="BLUS30099"},1,&back)); // a name that leaves the folder and a claim without a player are refused
    snprintf(path,sizeof path,"rm -rf %s",root); assert(!system(path));
    puts("PASS: library records, order, search, saves, history, compatibility database and performance log");
}
