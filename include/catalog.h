#pragma once
#include <stdint.h>
#include <stddef.h>
#define CATALOG_MAX 160
#define COVER_W 136
#define COVER_H 76
typedef struct {
    char title[128],id[24],version[24],category[8];
    char path[512],disc[384];
    uint8_t cover[COVER_H][COVER_W][4];
    int image, runnable;
    char diagnostic[96],boot_report[512];
    uint64_t volume_bytes,boot_bytes;
} Title;
void catalog_iso(Title *out,const char *path);
int parse_sfo(Title *out,const uint8_t *buf,size_t len);
unsigned catalog_scan(Title *entries,const char *root);
