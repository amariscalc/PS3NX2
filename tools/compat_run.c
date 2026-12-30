// SPDX-License-Identifier: MIT
// Runs one PS3 program that was not written for this emulator and records what happened:
//   compat_run <program> <out dir> [seconds] [press]
// Writes <name>.json, <name>.txt and the last picture as <name>.ppm. The pad stays idle, then presses Start and
// Cross near the end so that programs with an exit button can leave by themselves.
#include "guest.h"
#include "loader.h"
#include "platform.h"
#include "report.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
static double limit,begun; static unsigned frames,width,height; static uint8_t *last; static uint64_t blocks,loud; static unsigned colors;
static double now(void) { return (double)platform_microseconds()/1e6; }
static uint64_t clock_us(void *u) { (void)u; return platform_microseconds(); }
static void nap(void *u,uint32_t us) { (void)u; platform_sleep(us); }
static int poll(void *u) { (void)u; return now()-begun<limit; }
static int audio(void *u,const int16_t *p) { (void)u; ++blocks; for (unsigned i=0;i<512;i++) if (p[i]>64 || p[i]<-64) { ++loud; break; } return 1; }
static int present(void *u,const uint8_t *p,unsigned w,unsigned h,unsigned pitch) {
    (void)u; ++frames;
    if (w!=width || h!=height || !last) { free(last); last=malloc((size_t)w*h*3); width=w; height=h; }
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) memcpy(last+3*((size_t)y*w+x),p+(size_t)y*pitch+4*x+1,3);
    return now()-begun<limit;
}
static int pad(void *u,unsigned port,GuestPad *p) {
    (void)u; memset(p,0,sizeof *p);
    if (port) return 0;
    double at=now()-begun; p->connected=1; p->sticks=0x80808080u;
    if (at>limit*.7) p->buttons=(int)(at*4)&1?0x0800:0x40; // Start, Cross
    return 1;
}
static FILE *printed; static void tty(void *u,const char *p,size_t n) { (void)u; if (printed && ftell(printed)<4<<20) fwrite(p,1,n,printed); }
static int dialog(void *u,uint32_t kind,const char *text) { (void)u; (void)kind; printf("  dialog: %.120s\n",text); return strstr(text,"error")?-1:1; } // error messages stay until the title closes them
static int keyboard(void *u,const uint16_t *say,uint16_t *text,unsigned longest) {
    (void)u; (void)say; static const char typed[]="PS3NX2 typed this"; unsigned n=0;
    for (;typed[n] && n<longest;n++) text[n]=(uint8_t)typed[n];
    text[n]=0; return 1;
}
// CLIENT=port[:text]: the other end for programs that serve on a socket. What they send is the evidence.
static char heard[1<<16]; static size_t heard_bytes;
static void *client(void *arg) {
    char *text=strchr(arg,':'); struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons((uint16_t)atoi(arg)),.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    for (unsigned i=0;i<40;i++) {
        platform_sleep(250000);
        int fd=socket(AF_INET,SOCK_STREAM,0);
        if (!connect(fd,(struct sockaddr*)&a,sizeof a)) {
            if (text && send(fd,text+1,strlen(text+1),0)<0) return NULL;
            if (text && send(fd,"\n",1,0)<0) return NULL;
            for (ssize_t n;heard_bytes<sizeof heard-1 && (n=recv(fd,heard+heard_bytes,sizeof heard-1-heard_bytes,0))>0;) heard_bytes+=(size_t)n;
            close(fd); return NULL;
        }
        close(fd);
    }
    return NULL;
}
int main(int argc,char **argv) {
    if (argc<3 || strlen(argv[2])>500) return 1;
    static GuestReport r;
    limit=argc>3?atof(argv[3]):5;
    const char *name=strrchr(argv[1],'/'); name=name?name+1:argv[1];
    char base[700],path[900],folder[700]; snprintf(base,sizeof base,"%s/%.*s",argv[2],(int)(strcspn(name,".")),name);
    snprintf(folder,sizeof folder,"%s/disc/%.*s/PS3_GAME",argv[2],(int)strcspn(name,"."),name);
    snprintf(path,sizeof path,"%s/storage",argv[2]); mkdir(path,0777);
    char storage[600]; snprintf(storage,sizeof storage,"%s/storage",argv[2]); snprintf(path,sizeof path,"%s/dev_hdd0",storage); mkdir(path,0777);
    unsigned lanes=getenv("LANES")?(unsigned)atoi(getenv("LANES")):1,threads=getenv("SERIAL")==NULL;
    GuestIO io={.storage=storage,.present=present,.audio=audio,.pad=pad,.dialog=dialog,.tty=tty,.keyboard=keyboard,.network=getenv("NETWORK")!=NULL,.clock=clock_us,.idle=nap,.poll=poll,.budget=UINT64_MAX,.unbounded=1,.watchdog_us=20000000,
        .spu_workers=threads?2:0,.rsx_thread=(int)threads,.audio_thread=(int)threads,.ppu_lanes=threads?lanes:0};
    snprintf(path,sizeof path,"%s.tty",base); printed=fopen(path,"wb");
    begun=now();
    pthread_t other; char *peer=getenv("CLIENT");
    if (peer && !pthread_create(&other,NULL,client,peer)) pthread_detach(other);
    struct stat st; int has=!stat(folder,&st);
    const char *error=guest_run_io(argv[1],has?folder:NULL,&r,&io);
    snprintf(path,sizeof path,"%s.txt",base); FILE *f=fopen(path,"w"); if (f) { report_write(f,&r,error); fclose(f); }
    if (last) {
        static uint8_t seen[1<<15]; memset(seen,0,sizeof seen);
        for (size_t i=0;i<(size_t)width*height;i++) { unsigned k=last[3*i]>>3<<10|last[3*i+1]>>3<<5|last[3*i+2]>>3; if (!seen[k]) { seen[k]=1; ++colors; } }
        snprintf(path,sizeof path,"%s.ppm",base); f=fopen(path,"wb"); if (f) { fprintf(f,"P6 %u %u 255\n",width,height); fwrite(last,3,(size_t)width*height,f); fclose(f); }
    }
    if (printed) { fclose(printed); printed=NULL; }
    ReportStage stage=report_stage(&r,error);
    // Reached the time limit while alive, or ended with exit code zero
    const char *verdict=error?"rejected":r.exited?r.exit_code?"exits with an error":"finishes":r.cancelled?"keeps running":"stops";
    snprintf(path,sizeof path,"%s.json",base); f=fopen(path,"w");
    if (f) { fprintf(f,"{\"name\":\"%.*s\",\"verdict\":\"%s\",\"stage\":%d,\"frames\":%u,\"colors\":%u,\"width\":%u,\"height\":%u,\"audio_blocks\":%llu,\"audible_blocks\":%llu,\"exit\":%u,\"ppu\":%llu,\"spu\":%llu,\"draws\":%llu,\"reason\":\"",(int)strcspn(name,"."),name,verdict,(int)stage,frames,colors,width,height,(unsigned long long)blocks,(unsigned long long)loud,(unsigned)r.exit_code,(unsigned long long)r.steps,(unsigned long long)r.spu.steps,(unsigned long long)r.rsx.draws);
        const char *why=report_outcome(&r,error); if (r.missing_nid) fprintf(f,"%s ",hle_name(r.missing_module,r.missing_nid)?hle_name(r.missing_module,r.missing_nid):r.missing_module);
        for (;*why;why++) if (*why!='"' && *why!='\\') fputc(*why,f);
        fputs("\"}\n",f); fclose(f); }
    printf("%-18.*s %-20s %4u frames %5u colors %4llu/%llu audible  %s%s%s\n",(int)strcspn(name,"."),name,verdict,frames,colors,(unsigned long long)loud,(unsigned long long)blocks,report_outcome(&r,error),r.missing_nid?" ":"",r.missing_nid?hle_name(r.missing_module,r.missing_nid)?hle_name(r.missing_module,r.missing_nid):r.missing_module:"");
    if (*r.tty) printf("  tty: %.300s\n",r.tty);
    if (peer) { snprintf(path,sizeof path,"%s.net",base); f=fopen(path,"wb"); if (f) { fwrite(heard,1,heard_bytes,f); fclose(f); } printf("  socket: %zu bytes: %.200s\n",heard_bytes,heard); }
    free(last);
    return 0;
}
