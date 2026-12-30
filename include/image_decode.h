// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct { unsigned width,height,channels,depth,type,interlaced; int png; } ImageInfo; // type: PNG color type
int image_info(const uint8_t *data,size_t size,ImageInfo *out);
uint8_t *image_decode(const uint8_t *data,size_t size,unsigned *width,unsigned *height); // RGBA8, NULL when damaged
void image_free(uint8_t *);
