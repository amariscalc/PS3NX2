// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
// Copies an image to RGBA of another size. Guest pixels are big-endian XRGB, others RGBA.
void scale_image(uint8_t *out,size_t stride,unsigned width,unsigned height,const uint8_t *in,size_t pitch,unsigned w,unsigned h,int guest,int bilinear);
// FSR 1 on the CPU: edge adaptive enlargement, then sharpening from 0 to 100 percent. 0 when memory is short.
int upscale_image(uint8_t *out,size_t stride,unsigned width,unsigned height,const uint8_t *in,size_t pitch,unsigned w,unsigned h,int guest,unsigned sharpness);
