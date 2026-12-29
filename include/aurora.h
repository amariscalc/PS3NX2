#pragma once
#include <stdint.h>
enum { AURORA_W=1920, AURORA_H=1080 };
typedef struct {
    char files[32][128];
    unsigned count, selected, tab, test;
    char result[3][192];
    char gpu[96];
} Aurora;
int aurora_init(void);
void aurora_free(void);
const uint32_t *aurora_render(const Aurora *ui, double elapsed);
