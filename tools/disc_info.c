// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "guest.h"
#include "report.h"
#include "loader.h"
#include "self.h"
#include "iso9660.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
static uint64_t be(const uint8_t *p,unsigned n) { uint64_t v=0; while (n--) v=v<<8|*p++; return v; }
// What LV2 provides here. Kept next to dispatch() in source/guest.c.
static int provided(unsigned n) {
    static const uint16_t range[][2]={{1,1},{14,14},{18,18},{22,22},{25,25},{41,41},{43,49},{52,53},{56,56},{70,76},{82,83},{85,87},{90,94},{100,110},{114,114},{118,118},{120,139},{141,142},{144,145},{147,148},{150,161},{163,163},{165,166},{169,182},{184,188},{190,194},{196,197},{251,252},{324,325},{329,332},{334,335},{337,337},{341,343},{348,352},{402,403},{480,480},{483,483},{496,496},{801,809},{811,814},{818,818},{820,820},{831,832}};
    for (unsigned i=0;i<sizeof range/sizeof *range;i++) if (n>=range[i][0] && n<=range[i][1]) return 1;
    return 0;
}
static const struct { const char *name,*prefix[10]; } areas[]={
    {"threads and memory",{"sysPrxForUser","cellSync","sys_lv2coredump",NULL}},{"SPU and SPURS",{"cellSpurs","sys_spu","cellOvis","cellDaisy",NULL}},{"graphics",{"cellGcm","cellResc","cellVideoOut","cellDmux","cellVdec","cellGem",NULL}},
    {"audio",{"cellAudio","cellAdec","cellAtrac","cellVoice","cellMic","cellSail",NULL}},{"controllers",{"sys_io","cellPad","cellKb","cellMouse","cellCamera",NULL}},{"files and discs",{"sys_fs","cellFs","cellFiber",NULL}},
    {"system utilities",{"cellSysutil","cellSaveData","cellGame","cellSysmodule","cellRtc","cellUserInfo","cellMsgDialog","cellOskDialog",NULL}},{"pictures and fonts",{"cellPng","cellJpg","cellGif","cellFont","cellFontFT","cellL10n",NULL}},
    {"network",{"cellNet","sys_net","cellHttp","cellSsl","sceNp","cellRudp",NULL}},{"others",{"",NULL}}};
enum { AREAS=sizeof areas/sizeof *areas };
static unsigned area_of(const char *module) { for (unsigned i=0;i<AREAS;i++) for (unsigned k=0;areas[i].prefix[k];k++) if (!strncmp(module,areas[i].prefix[k],strlen(areas[i].prefix[k]))) return i; return AREAS-1; }
static void quoted(FILE *f,const char *s) { fputc('"',f); for (;*s;s++) if ((unsigned char)*s>=32) { if (*s=='"' || *s=='\\') fputc('\\',f); fputc(*s,f); } fputc('"',f); }
// Static compatibility report of an executable the user supplies. Nothing is executed.
static int dependencies(const char *path,const char *disc,const char *json) {
    IsoExtent boot={0};
    FILE *f=disc && !strncmp(path,"USRDIR/",7)?iso_open_member(disc,path,&boot):fopen(path,"rb");
    if (!f) { puts("dependencies=boot file cannot be opened"); return 2; }
    size_t n=(size_t)boot.size;
    long start=ftell(f);
    if (!n) { fseek(f,0,SEEK_END); n=(size_t)ftell(f); fseek(f,start,SEEK_SET); }
    uint8_t *file=n>64 && n<=256u<<20?malloc(n):NULL;
    int ok=file && fread(file,1,n,f)==n;
    fclose(f);
    if (!ok) { free(file); puts("dependencies=boot file cannot be read"); return 2; }
    const char *container="ELF";
    if (self_detect(file,n)) {
        uint8_t *elf=NULL; size_t size=0;
        SelfStatus st=self_extract(file,n,&elf,&size);
        free(file);
        if (st!=SELF_OK) { printf("dependencies=%s\n",self_status(st)); return 2; } // protected programs are not decrypted here
        file=elf; n=size; container="SELF without encryption";
    }
    FILE *out=json?fopen(json,"w"):NULL;
    if (json && !out) { puts("dependencies=report cannot be written"); free(file); return 1; }
    printf("container=%s\n\nSegments: type flags address file_bytes memory_bytes\n",container);
    if (out) fprintf(out,"{\n  \"container\": \"%s\",\n  \"segments\": [",container);
    uint64_t table=be(file+32,8); unsigned entry=(unsigned)be(file+54,2),count=(unsigned)be(file+56,2),written=0;
    // System calls: "sc" with the last constant that reached r11 in the instructions before it
    unsigned calls[1024]={0},unclear=0,spu=0,paths=0,modules=0; uint64_t spu_bytes=0; static char text[48][96],prx[48][96]; struct { uint64_t at; uint32_t entry,size; } image_at[256];
    for (unsigned i=0;i<count && entry>=56 && table<=n && (uint64_t)(i+1)*entry<=n-table;i++) {
        const uint8_t *h=file+table+(size_t)i*entry; unsigned flags=(unsigned)be(h+4,4);
        uint64_t at=be(h+8,8),va=be(h+16,8),bytes=be(h+32,8);
        printf("  %08llX %c%c%c %08llX %9llu %9llu\n",(unsigned long long)be(h,4),flags&4?'r':'-',flags&2?'w':'-',flags&1?'x':'-',(unsigned long long)va,(unsigned long long)bytes,(unsigned long long)be(h+40,8));
        if (out) fprintf(out,"%s\n    {\"type\": %llu, \"flags\": %u, \"address\": %llu, \"file\": %llu, \"memory\": %llu}",written++?",":"",(unsigned long long)be(h,4),flags&7,(unsigned long long)va,(unsigned long long)bytes,(unsigned long long)be(h+40,8));
        if (be(h,4)!=1 || at>n || bytes>n-at) continue;
        const uint8_t *p=file+at;
        if (flags&1) for (uint64_t k=0;k+4<=bytes;k+=4) if (be(p+k,4)==0x44000002) {
            unsigned number=0;
            for (uint64_t q=4;q<=64 && q<=k;q+=4) { uint32_t w=(uint32_t)be(p+k-q,4); if (w==0x44000002 || w==0x4e800020) break; if (w>>16==0x3960) { number=w&0xffff; break; } }
            if (number && number<1024) ++calls[number]; else ++unclear;
        }
        for (uint64_t k=0;k+52<=bytes;k+=4) if (!memcmp(p+k,"\x7f" "ELF\x01\x02",6) && be(p+k+18,2)==23) { // SPU programs travel as big-endian ELF32
            unsigned ph=(unsigned)be(p+k+44,2); uint64_t end=0,pt=be(p+k+28,4);
            for (unsigned q=0;q<ph && q<32 && k+pt+(q+1)*32<=bytes;q++) { const uint8_t *e=p+k+pt+q*32; uint64_t last=be(e+4,4)+be(e+16,4); if (be(e,4)==1 && last>end) end=last; }
            if (spu<256) { image_at[spu].at=va+k; image_at[spu].entry=(uint32_t)be(p+k+24,4); image_at[spu].size=(uint32_t)end; }
            ++spu; spu_bytes+=end;
        }
        for (uint64_t k=0;k+8<=bytes;k++) if (p[k]=='/' && (!k || p[k-1]<32 || p[k-1]>126) && (!memcmp(p+k,"/dev_",5) || !memcmp(p+k,"/app_",5) || !memcmp(p+k,"/host_",6))) {
            uint64_t len=0; while (k+len<bytes && p[k+len]>=32 && p[k+len]<127 && len<95) ++len;
            int seen=0; for (unsigned q=0;q<paths;q++) seen|=!strncmp(text[q],(const char*)p+k,len) && !text[q][len];
            if (!seen && paths<48) { memcpy(text[paths],p+k,len); text[paths++][len]=0; }
            k+=len;
        }
        for (uint64_t k=5;k+1<=bytes;k++) if (!p[k] && (!memcmp(p+k-5,".sprx",5) || !memcmp(p+k-4,".prx",4))) {
            uint64_t from=k; while (from && p[from-1]>32 && p[from-1]<127 && k-from<95) --from;
            int seen=0; for (unsigned q=0;q<modules;q++) seen|=!strcmp(prx[q],(const char*)p+from);
            if (!seen && modules<48 && k-from>5) strcpy(prx[modules++],(const char*)p+from);
        }
    }
    static ExecImage image; static Linker link; static Ppu c;
    GuestMap *map=guest_map_create();
    if (!map || !guest_map_add(map,0x4ff00000,0x100000)) return 1;
    ppu_init(&c,NULL,0,0);
    c.map=map;
    const char *error=loader_exec(&c,file,n,&image,&link);
    free(file);
    if (error) { printf("loader=%s\n",error); if (out) { fprintf(out,"\n  ],\n  \"loader\": "); quoted(out,error); fputs("\n}\n",out); fclose(out); } return 2; }
    printf("loader=accepted entry=%08X toc=%08X tls_bytes=%u sdk=%08X priority=%u stack=%u\n",image.entry,image.toc,image.tls_size,image.sdk,image.priority,image.stack_size);
    if (out) fprintf(out,"\n  ],\n  \"loader\": \"accepted\", \"entry\": %u, \"tls\": %u, \"sdk\": \"%08X\",\n  \"imports\": [",image.entry,image.tls_size,image.sdk);
    static const char *names[]={"unknown NID","not implemented","not compatible","partial","complete"};
    unsigned total[5]={0},variables=0,by_area[AREAS][5]={{0}},listed=0;
    char module[48]="";
    for (int pass=0;pass<2;pass++) for (unsigned i=0;i<link.import_count;i++) {
        const PrxImport *m=link.imports+i;
        if (m->variable) { variables+=!pass; if (pass) printf("  variable %s %08X\n",m->module,m->nid); continue; }
        const char *name; HleLevel level=hle_level(m->module,m->nid,&name);
        if (!pass) { ++total[level]; ++by_area[area_of(m->module)][level]; continue; }
        if (strcmp(module,m->module)) { snprintf(module,sizeof module,"%s",m->module); printf("\n%s\n",module); }
        printf("  %08X %-46s %s\n",m->nid,name?name:"",names[level]);
        if (out) { fprintf(out,"%s\n    {\"module\": ",listed++?",":""); quoted(out,m->module); fprintf(out,", \"nid\": \"%08X\", \"name\": ",m->nid); quoted(out,name?name:""); fprintf(out,", \"state\": \"%s\"}",names[level]); }
    }
    unsigned all=total[0]+total[1]+total[2]+total[3]+total[4];
    printf("\nImports: %u functions, %u variables. %u complete, %u partial, %u not implemented, %u not compatible, %u unknown.\n",all,variables,total[4],total[3],total[1],total[2],total[0]);
    puts("\nBy area: provided / imported");
    if (out) fprintf(out,"\n  ],\n  \"areas\": {");
    for (unsigned i=0,first=1;i<AREAS;i++) {
        unsigned sum=0; for (unsigned k=0;k<5;k++) sum+=by_area[i][k];
        if (!sum) continue;
        printf("  %-22s %4u / %-4u\n",areas[i].name,by_area[i][3]+by_area[i][4],sum);
        if (out) fprintf(out,"%s\n    \"%s\": {\"provided\": %u, \"imported\": %u}",first?"":",",areas[i].name,by_area[i][3]+by_area[i][4],sum);
        first=0;
    }
    if (link.export_count) { puts("\nExports"); for (unsigned i=0;i<link.export_count;i++) if (link.exports[i].owner!=~0u) printf("  %-28s %08X at %08X%s\n",link.exports[i].module,link.exports[i].nid,link.exports[i].address,link.exports[i].variable?" (variable)":""); }
    unsigned used=0,absent=0;
    for (unsigned i=0;i<1024;i++) if (calls[i]) { ++used; absent+=!provided(i); }
    printf("\nSystem calls in the code: %u different, %u of them not provided",used,absent);
    if (out) fprintf(out,"\n  },\n  \"system_calls\": [");
    unsigned first=1;
    for (unsigned i=0;i<1024;i++) if (calls[i]) {
        if (!provided(i)) printf("%s%u",first++==1?": ":", ",i);
    }
    first=1;
    if (out) for (unsigned i=0;i<1024;i++) if (calls[i]) { fprintf(out,"%s{\"number\": %u, \"places\": %u, \"provided\": %s}",first?"":", ",i,calls[i],provided(i)?"true":"false"); first=0; }
    printf("%s\n",unclear?"":"."); if (unclear) printf("  %u more places where the number is not a nearby constant.\n",unclear);
    printf("\nSPU programs inside: %u, %llu bytes\n",spu,(unsigned long long)spu_bytes);
    for (unsigned i=0;i<spu && i<256;i++) printf("  at %08llX entry %05X, %u bytes\n",(unsigned long long)image_at[i].at,image_at[i].entry,image_at[i].size);
    if (out) { fprintf(out,"],\n  \"spu_programs\": %u, \"spu_bytes\": %llu,\n  \"modules\": [",spu,(unsigned long long)spu_bytes); for (unsigned i=0;i<modules;i++) { if (i) fputs(", ",out); quoted(out,prx[i]); } fputs("],\n  \"paths\": [",out); for (unsigned i=0;i<paths;i++) { if (i) fputs(", ",out); quoted(out,text[i]); } fputs("],\n",out); }
    if (modules) { puts("\nModules named in the data"); for (unsigned i=0;i<modules;i++) printf("  %s\n",prx[i]); }
    if (paths) { puts("\nPaths named in the data"); for (unsigned i=0;i<paths;i++) printf("  %s\n",text[i]); }
    // What will stop it, as far as this can be told without running it
    puts("\nOutlook");
    printf("  %s\n",total[0]+total[1]+total[2]+absent?"Some of what it names is not provided.":"Every import and system call it names is provided.");
    if (total[0]+total[1]+total[2]) { puts("  Without an implementation, by area:"); for (unsigned i=0;i<AREAS;i++) if (by_area[i][0]+by_area[i][1]+by_area[i][2]) printf("    %-22s %u\n",areas[i].name,by_area[i][0]+by_area[i][1]+by_area[i][2]); }
    puts("  An import that is not provided stops the title only when it is called. Run with --run to see the first one.");
    if (out) { fprintf(out,"  \"totals\": {\"complete\": %u, \"partial\": %u, \"missing\": %u, \"incompatible\": %u, \"unknown\": %u, \"system_calls_missing\": %u}\n}\n",total[4],total[3],total[1],total[2],total[0],absent); fclose(out); printf("report=%s\n",json); }
    loader_release(&link); guest_map_destroy(map);
    return 0;
}
int main(int argc,char **argv) {
    if ((argc==3 || argc==4) && !strcmp(argv[2],"--deps")) { // a bare ELF or SELF, or an image
        size_t n=strlen(argv[1]);
        if (n<4 || (strcmp(argv[1]+n-4,".iso") && strcmp(argv[1]+n-4,".ISO"))) return dependencies(argv[1],NULL,argc==4?argv[3]:NULL);
        Title *t=calloc(1,sizeof *t);
        if (!t) return 1;
        catalog_iso(t,argv[1]);
        printf("title=%s\nid=%s\nversion=%s\nstatus=%s\n",t->title,t->id,t->version,t->diagnostic);
        int rc=t->path[0]?dependencies(t->path,t->disc,argc==4?argv[3]:NULL):2;
        free(t);
        return rc;
    }
    int run=argc==3 && !strcmp(argv[2],"--run");
    if (argc!=2 && !run) { fprintf(stderr,"Usage: %s game.iso [--run | --deps [report.json]]   or   program.elf --deps [report.json]\n",argv[0]); return 1; }
    Title *t=calloc(1,sizeof *t);
    if (!t) return 1;
    catalog_iso(t,argv[1]);
    printf("volume_bytes=%llu\ntitle=%s\nid=%s\nversion=%s\ncover=%d\nboot=%s\nboot_bytes=%llu\nstatus=%s\n",
        (unsigned long long)t->volume_bytes,t->title,t->id,t->version,t->image,t->path,
        (unsigned long long)t->boot_bytes,t->diagnostic);
    fputs(t->boot_report,stdout);
    if (run && !t->runnable) puts("execution=not_started");
    int rc=t->runnable?0:2;
    if (run && t->runnable) {
        static GuestReport r;
        // Bounded, but long enough to get through a title's startup code.
        const GuestIO io={.budget=UINT64_C(2000000000),.unbounded=1};
        const char *err=guest_run_io(t->path,t->disc,&r,&io);
        report_write(stdout,&r,err);
        if (err || !r.exited) rc=3;
    }
    free(t);
    return rc;
}
