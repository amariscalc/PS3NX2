// SPDX-License-Identifier: MIT
#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define LIST(name,...) static const char *const name[]={__VA_ARGS__}
#define NUMBERS(name,...) static const uint16_t name[]={__VA_ARGS__}
LIST(ppu,"JIT ARM64","Intérprete"); LIST(spu,"Recompilador ARM64","Intérprete"); LIST(gfx,"Drako3D","Software"); LIST(profile,"Compatibilidad","Equilibrado","Rendimiento","Desarrollador","Manual");
LIST(threads,"Un hilo, repetible","Automático","1 para SPU","2 para SPU","3 para SPU","4 para SPU"); LIST(present,"Directa","Con copia"); LIST(buffers,"Doble","Triple"); NUMBERS(buffers_n,2,3); LIST(dynamic,"No","Hacia 30 FPS","Hacia 60 FPS"); NUMBERS(dynamic_n,0,30,60);
LIST(sharp,"0 %","25 %","50 %","75 %","100 %"); NUMBERS(sharp_n,0,25,50,75,100);
LIST(res,"360p","480p","540p","720p","900p","1080p"); NUMBERS(res_n,50,67,75,100,125,150); LIST(filter,"Sin filtro","Bilineal","FSR 1 por CPU","FSR 1 por GPU"); LIST(lanes,"Uno por turnos","Automático","2 a la vez","3 a la vez","4 a la vez"); LIST(network,"Solo esta consola","Permitida"); LIST(vram,"64 MiB","128 MiB","256 MiB"); NUMBERS(vram_n,64,128,256);
LIST(volume,"Silencio","25 %","50 %","75 %","100 %","125 %"); NUMBERS(volume_n,1,25,50,75,100,125); LIST(latency,"Baja (3 bloques)","Media (5 bloques)","Alta (8 bloques)"); NUMBERS(latency_n,3,5,8);
LIST(zone,"0 %","5 %","12 %","20 %","30 %"); NUMBERS(zone_n,0,5,12,20,30); LIST(onoff,"No","Sí"); LIST(layout,"Posición PlayStation","Letras de Nintendo","Personalizada"); LIST(overlay,"No","FPS","Completa");
LIST(modules,"Propios","Tu firmware"); LIST(dog,"Nunca","10 s","20 s","60 s"); NUMBERS(dog_n,0,10,20,60); LIST(log,"Al detenerse","Siempre con JSON");
const SettingInfo setting_info[SET_COUNT]={
    {"mode","Perfil","Ajusta hilos, resolución, presentación e información a la vez",5,profile,NULL,1},
    {"ppu","Motor PPU","El intérprete sirve para comparar resultados",2,ppu,NULL,0},
    {"spu","Motor SPU","El intérprete sirve para comparar resultados",2,spu,NULL,0},
    {"threads","Núcleos","Un hilo da siempre el mismo resultado. Automático reparte SPU, RSX y audio",6,threads,NULL,1},
    {"graphics","Gráficos","Software es la referencia. Drako3D necesita la compilación con UAM2",2,gfx,NULL,0},
    {"present","Presentación","Directa no copia la imagen por la CPU. FSR 1 usa la copia",2,present,NULL,0},
    {"buffers","Búferes de imagen","Triple evita esperas a costa de un fotograma de retraso",2,buffers,buffers_n,1},
    {"internal","Resolución interna","Relativa a un juego de 720p. Solo con Drako3D",6,res,res_n,3},
    {"dynamic","Resolución dinámica","Baja la resolución interna cuando un fotograma tarda demasiado",3,dynamic,dynamic_n,0},
    {"filter","Escalado de salida","Cómo se amplía la imagen a la pantalla. Por GPU no copia la imagen",4,filter,NULL,1},
    {"sharpness","Nitidez","Realce de FSR 1",5,sharp,sharp_n,2},
    {"vram","Memoria local","256 MiB como la consola. Menos ahorra memoria",3,vram,vram_n,2},
    {"volume","Volumen","",6,volume,volume_n,4},
    {"latency","Latencia de audio","Más bloques evitan cortes a costa de retraso",3,latency,latency_n,1},
    {"deadzone","Zona muerta","Recorrido de las palancas que se ignora",5,zone,zone_n,2},
    {"rumble","Vibración","",2,onoff,NULL,1},
    {"layout","Botones","Posición: B es Cruz y A es Círculo",3,layout,NULL,0},
    {"overlay","Información en pantalla","Durante la ejecución",3,overlay,NULL,0},
    {"modules","Módulos de sistema","Tu firmware: usa las PRX descifradas de tu consola que haya en dev_flash",2,modules,NULL,0},
    {"watchdog","Detectar bloqueos","Detiene un título sin actividad y vuelve aquí",4,dog,dog_n,2},
    {"log","Informe","last-run.txt y last-run.json",2,log,NULL,1},
    {"ppu_lanes","Hilos PPU","Cuántos hilos PPU del título se ejecutan a la vez. Necesita Núcleos distinto de un hilo",5,lanes,NULL,1},
    {"network","Red","Sockets del título. Solo esta consola no deja salir nada",2,network,NULL,0},
};
const char *const setting_buttons[12]={"Cruz","Círculo","Cuadrado","Triángulo","L1","R1","L2","R2","L3","R3","Start","Select"};
void settings_defaults(Settings *s) {
    for (unsigned i=0;i<SET_COUNT;i++) s->value[i]=(uint8_t)setting_info[i].standard;
    for (unsigned i=0;i<12;i++) s->map[i]=(uint8_t)i;
}
static const uint8_t governed[]={SET_THREADS,SET_PRESENT,SET_RESOLUTION,SET_DYNAMIC,SET_FILTER,SET_OVERLAY,SET_WATCHDOG};
static void apply_profile(Settings *s) {
    static const uint8_t values[4][sizeof governed]={
        {0,1,3,0,1,0,3},  // Compatibility: one thread, every frame readable by the CPU
        {1,0,3,0,1,0,2},  // Balanced
        {1,0,2,2,1,0,2},  // Performance: 540p at most, less when 60 FPS are out of reach
        {1,0,3,0,1,2,0}}; // Developer: all counters, no watchdog
    if (s->value[SET_PROFILE]<4) for (unsigned i=0;i<sizeof governed;i++) s->value[governed[i]]=values[s->value[SET_PROFILE]][i];
}
void settings_step(Settings *s,unsigned which,int by) {
    if (which>=SET_COUNT) return;
    int n=(int)setting_info[which].count;
    s->value[which]=(uint8_t)(((int)s->value[which]+by%n+n)%n);
    if (which==SET_PROFILE) apply_profile(s);
    else for (unsigned i=0;i<sizeof governed;i++) if (which==governed[i]) s->value[SET_PROFILE]=4;
}
unsigned settings_workers(const Settings *s,unsigned cores) {
    unsigned v=s->value[SET_THREADS];
    if (!v) return 0;
    if (v>1) return v-1;
    // The PPU keeps its core. The RSX thread waits most of the time with a GPU, so it shares.
    return cores<3?1:cores-2>6?6:cores-2;
}
unsigned settings_lanes(const Settings *s,unsigned cores) {
    unsigned v=s->value[SET_LANES];
    if (!s->value[SET_THREADS] || !v) return 0;
    return v>1?v-1:cores>=6?1:0; // SPU workers use most cores, and two PPU threads is what the console has
}
unsigned settings_number(const Settings *s,unsigned w) { return setting_info[w].numbers?setting_info[w].numbers[s->value[w]]:s->value[w]; }
const char *settings_name(const Settings *s,unsigned w) { return setting_info[w].names[s->value[w]]; }
int settings_load(Settings *s,const char *path) {
    FILE *f=fopen(path,"r");
    if (!f) return 0;
    char line[96];
    while (fgets(line,sizeof line,f)) {
        char *eq=strchr(line,'=');
        if (!eq) continue;
        *eq=0;
        char *end;
        unsigned long v=strtoul(eq+1,&end,10);
        if (end==eq+1) continue;
        for (unsigned i=0;i<SET_COUNT;i++) if (!strcmp(line,setting_info[i].key) && v<setting_info[i].count) s->value[i]=(uint8_t)v;
        unsigned b;
        if (sscanf(line,"button%u",&b)==1 && b<12 && v<12) s->map[b]=(uint8_t)v;
    }
    fclose(f);
    return 1;
}
int settings_save(const Settings *s,const Settings *base,const char *path) {
    char part[512];
    if (snprintf(part,sizeof part,"%s.tmp",path)>=(int)sizeof part) return 0;
    FILE *f=fopen(part,"w");
    if (!f) return 0;
    for (unsigned i=0;i<SET_COUNT;i++) if (!base || base->value[i]!=s->value[i]) fprintf(f,"%s=%u\n",setting_info[i].key,s->value[i]);
    for (unsigned i=0;i<12;i++) if (!base || base->map[i]!=s->map[i]) fprintf(f,"button%u=%u\n",i,s->map[i]);
    int ok=!ferror(f);
    ok=!fclose(f) && ok;
    if (ok) { remove(path); ok=!rename(part,path); } // FAT has no replacing rename
    if (!ok) remove(part);
    return ok;
}
void settings_text(const Settings *s,char *out,size_t size) {
    size_t n=0;
    out[0]=0;
    for (unsigned i=0;i<SET_COUNT && n<size;i++) { int w=snprintf(out+n,size-n,"%s%s=%u",i?" ":"",setting_info[i].key,settings_number(s,i)); if (w<0) return; n+=(size_t)w; }
}
