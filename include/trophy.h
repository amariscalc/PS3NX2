// SPDX-License-Identifier: GPL-2.0-only
// Trophy sets: the TROPHY.TRP archive, its configuration and the record of what the player unlocked.
#pragma once
#include <stddef.h>
#include <stdint.h>
enum { TROPHIES=128, TROPHY_PLATINUM=1, TROPHY_GOLD, TROPHY_SILVER, TROPHY_BRONZE };
typedef struct { char name[33]; size_t offset,size; } TrophyFile;
typedef struct { int present,grade,hidden,platinum; char name[128],detail[1024]; } Trophy; // platinum: the trophy this one counts for, or -1
typedef struct { unsigned count; char title[128],detail[1024]; Trophy item[TROPHIES]; uint64_t unlocked[TROPHIES]; } TrophySet; // unlocked: cellRtc tick, 0 locked
// Entries of an archive, -1 when it is damaged
int trophy_files(const uint8_t *data,size_t size,TrophyFile *,int most);
int trophy_parse(TrophySet *,const char *xml,size_t size); // keeps "unlocked"
enum { TROPHY_RECORD=16+8*TROPHIES };
void trophy_save(const TrophySet *,uint8_t record[TROPHY_RECORD]);
int trophy_load(TrophySet *,const uint8_t *record,size_t size);
int trophy_platinum(const TrophySet *,unsigned id); // the platinum trophy that unlocking id completes, or -1
