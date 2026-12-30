// SPDX-License-Identifier: MIT
// What PS3NX2 remembers about each title, how the library orders them, and the
// circular history of runs. Plain files, no console dependency.
#pragma once
#include "catalog.h"
#include "report.h"
typedef struct { uint8_t stage,mark,favorite; unsigned runs; uint64_t last_run,seconds; char outcome[96]; } Record;
// stage: ReportStage + 1 as observed. mark: set by the user, 1 menu, 2 in game, 3 playable, 4 intro, never by the emulator
typedef enum { SORT_NAME, SORT_RECENT, SORT_TIME, SORT_STATE, SORTS } LibrarySort;
extern const char *const library_sorts[SORTS];
void title_key(const Title *,char out[64]);                     // file name for everything that belongs to a title
const char *title_region(const Title *);                       // from the identifier, "" when unknown
int record_load(Record *,const char *root,const Title *);
int record_save(const Record *,const char *root,const Title *);
void record_run(Record *,ReportStage,const char *outcome,uint64_t now,uint64_t seconds);
const char *record_state(const Record *);
// Writes the visible titles to out: matching text (case and accents of ASCII ignored), favorites first.
unsigned library_order(const Title *,const Record *,unsigned count,LibrarySort,int only_favorites,const char *search,unsigned out[CATALOG_MAX]);
unsigned long long title_saves(const char *root,const Title *,unsigned *folders); // bytes under dev_hdd0 savedata whose folder starts with the identifier
typedef struct { unsigned ready,pending; unsigned long long bytes; } ShaderStore;
ShaderStore shader_store(const char *root,int clear); // compiled shaders, and SPIR-V that waits for a computer. clear removes only the latter
// Run history: at most `keep` numbered pairs of .txt and .json, the oldest are replaced.
enum { HISTORY_KEEP=30 };
int history_add(const char *root,const GuestReport *,const char *error,const ReportContext *,unsigned *number);
int history_export(const char *root,const char *name,const char *const *files,unsigned count,char out[256]); // one text file with all of them
// Samples of a run, twice a second, for the graphs
enum { PERF_SAMPLES=600 };
typedef struct { float fps,ms,worst,busy,ppu,spu,rsx,memory,scale,draws; } PerfSample;
typedef struct { unsigned count; PerfSample at[PERF_SAMPLES]; } PerfLog; // the newest PERF_SAMPLES of count
const PerfSample *perf_at(const PerfLog *,unsigned index);     // 0 is the oldest kept
unsigned perf_size(const PerfLog *);
void perf_add(PerfLog *,const PerfSample *);
