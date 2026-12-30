// SPDX-License-Identifier: MIT
// SAVEDATA: automatic saving and loading through the callbacks of cellSaveData.
#include "guest.h"
typedef struct { s32 result; u32 progress; s32 need; u32 message,user; } Result;
typedef struct { s32 free; u32 fresh; u64 time[3]; char dir[32]; char title[128],subtitle[128],detail[1024]; u32 attribute,level; char list[8],rest[256]; u32 bind; s32 size,system; u32 files,listed,entries; } Stat;
typedef struct { u32 param,recreate,indicator; } StatSet;
typedef struct { u32 done; } FileGet;
typedef struct { u32 operation,reserved,type; u8 key[16]; u32 name,offset,size,room,buffer; } FileSet;
typedef struct { u32 count,listed,entries; } ListGet;
typedef struct { u32 dir,icon,option; } FixedSet;
typedef struct { u32 dirs,files,reserved[6],size,buffer; } Buffer;
typedef struct { char title[128],subtitle[128],detail[1024]; u32 attribute,level; char list[8],rest[256]; } Param;
extern s32 cellSaveDataAutoSave2(u32,const char *,u32,Buffer *,void *,void *,u32,void *),cellSaveDataAutoLoad2(u32,const char *,u32,Buffer *,void *,void *,u32,void *);
extern s32 cellSaveDataFixedLoad2(u32,void *,Buffer *,void *,void *,void *,u32,void *);
static u8 scratch[8192] ALIGN(16),world[3000] ALIGN(16),loaded[3000] ALIGN(16),notes[64] ALIGN(16);
static Buffer buffer={16,16,{0},sizeof scratch,0};
static Param param; static u32 step,seen_files,seen_fresh; static char title[128],subtitle[128];
static void copy(char *d,const char *s) { while ((*d++=*s++)) {} }
static int same(const char *a,const char *b) { while (*a && *a==*b) { ++a; ++b; } return *a==*b; }
static void save_stat(Result *r,Stat *g,StatSet *s) { (void)r; seen_fresh=g->fresh; copy(param.title,"PS3NX2 SAVEDATA"); copy(param.subtitle,"Nivel 3"); copy(param.detail,"Prueba de guardado"); copy(param.list,"L3"); s->param=EA(&param); s->recreate=2; step=0; }
static void save_file(Result *r,FileGet *g,FileSet *s) {
    switch (step++) {
    case 0: s->operation=1; s->type=0; s->name=EA("WORLD.BIN"); s->size=sizeof world; s->room=sizeof world; s->buffer=EA(world); break;
    case 1: if (g->done!=sizeof world) { r->result=-2; return; } s->operation=1; s->type=1; s->name=EA("NOTES.TXT"); s->size=11; s->room=64; s->buffer=EA("primera vez"); break;
    case 2: s->operation=3; s->type=1; s->name=EA("NOTES.TXT"); s->offset=8; s->size=3; s->room=64; s->buffer=EA("VEZ"); break;
    default: r->result=1;
    }
}
static void load_stat(Result *r,Stat *g,StatSet *s) { (void)s; seen_fresh=g->fresh; seen_files=g->files; copy(title,g->title); copy(subtitle,g->subtitle); step=0; if (g->fresh) r->result=-4; }
static void load_file(Result *r,FileGet *g,FileSet *s) {
    switch (step++) {
    case 0: s->type=0; s->name=EA("WORLD.BIN"); s->size=sizeof loaded; s->room=sizeof loaded; s->buffer=EA(loaded); break;
    case 1: if (g->done!=sizeof loaded) { r->result=-3; return; } s->type=1; s->name=EA("NOTES.TXT"); s->size=64; s->room=64; s->buffer=EA(notes); break;
    default: r->result=g->done==11?1:-3;
    }
}
static u32 folders; static char chosen[32];
static void choose(Result *r,ListGet *g,FixedSet *s) { folders=g->listed; if (!g->listed) { r->result=-4; return; } copy(chosen,(const char*)(unsigned long)g->entries); s->dir=EA(chosen); }
static u32 opd[5][2];
int main(void) {
    const void *functions[5]={(void*)save_stat,(void*)save_file,(void*)load_stat,(void*)load_file,(void*)choose};
    for (u32 i=0;i<5;i++) descriptor(opd[i],functions[i]);
    for (u32 i=0;i<sizeof world;i++) world[i]=(u8)(i*31+(i>>8));
    buffer.buffer=EA(scratch);
    // Nothing there yet: the title decides that this is an error
    CHECK((u32)cellSaveDataAutoLoad2(0,"PS3NX2NONE",0,&buffer,opd[2],opd[3],0,0)==0x8002b401u && seen_fresh);
    CHECK((u32)cellSaveDataAutoLoad2(0,"../ESCAPE",0,&buffer,opd[2],opd[3],0,0)==0x8002b404u);
    CHECK(!cellSaveDataAutoSave2(0,"PS3NX2SAVE01",0,&buffer,opd[0],opd[1],0,0));
    CHECK(!cellSaveDataAutoLoad2(0,"PS3NX2SAVE01",0,&buffer,opd[2],opd[3],0,0));
    CHECK(!seen_fresh && seen_files==2 && same(title,"PS3NX2 SAVEDATA") && same(subtitle,"Nivel 3") && same((char*)notes,"primera VEZ"));
    for (u32 i=0;i<sizeof world;i++) { CHECK(loaded[i]==world[i]); loaded[i]=0; }
    struct { u32 type,order,prefix,reserved; } list={0,0,EA("PS3NX2SAVE"),0};
    CHECK(!cellSaveDataFixedLoad2(0,&list,&buffer,opd[4],opd[2],opd[3],0,0) && folders==1 && same(chosen,"PS3NX2SAVE01"));
    for (u32 i=0;i<sizeof world;i++) CHECK(loaded[i]==world[i]);
    _sys_printf("SAVEDATA %d files, title, list, partial write",(int)seen_files);
    return 42;
}
