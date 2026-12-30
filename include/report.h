// SPDX-License-Identifier: MIT
#pragma once
#include "guest.h"
#include <stdio.h>
// Full run report: outcome, loader, engine, registers and the last service calls.
void report_write(FILE *out,const GuestReport *r,const char *error);
typedef struct { const char *version,*commit,*title,*id,*boot,*config; } ReportContext;
void report_json(FILE *out,const GuestReport *r,const char *error,const ReportContext *);
const char *report_outcome(const GuestReport *r,const char *error);
// How far a run got. Only what was observed, in this order.
typedef enum { REPORT_REJECTED, REPORT_LOADS, REPORT_BOOTS, REPORT_FRAMES, REPORT_DRAWS, REPORT_FINISHED } ReportStage;
ReportStage report_stage(const GuestReport *r,const char *error);
