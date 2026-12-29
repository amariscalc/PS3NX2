// SPDX-License-Identifier: MIT
#pragma once
#include "guest.h"
#include <stdio.h>
// Full run report: outcome, loader, engine, registers and the last service calls.
void report_write(FILE *out,const GuestReport *r,const char *error);
