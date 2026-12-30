// SPDX-License-Identifier: MIT
// RSX microcode to SPIR-V 1.0. The same modules feed UAM2 on the console and a
// Vulkan driver in the host tests.
#pragma once
#include "rsx_shader.h"
enum { RSX_FLAG_VULKAN=1, RSX_FLAG_TWO_SIDE=2, RSX_FLAG_FLAT=4, RSX_FLAG_WIDE=8, RSX_FLAG_DEPTH=16, RSX_FLAG_WPOS_FLIP=32, RSX_FLAG_POINT=64 };
typedef struct {          // everything outside the microcode that changes the code
    uint8_t flags,fog,alpha,targets; // alpha: comparison 0..7, seven passes. fog: mode bits of 0x8cc
    uint8_t dimension[16];           // 2, 3 or 4 for cube
    uint16_t coord2;                 // interpolators whose z and w are forced
} RsxShaderKey;
typedef struct { float scale[4],offset[4]; uint32_t booleans,pad[3]; float constant[512][4]; } RsxVertexUniform;
typedef struct { float alpha_ref,height,window[2],fog[4],scale[16][4],literal[RSX_FP_MAX][4]; } RsxFragmentUniform;
// Both return a malloc'ed module, or NULL with a reason.
uint32_t *rsx_spirv_vertex(const RsxProgram *,const RsxShaderKey *,size_t *words,const char **error);
uint32_t *rsx_spirv_fragment(const RsxProgram *,const RsxShaderKey *,size_t *words,const char **error);
// Bindings. Vulkan: set 0 with fragment resources first; UAM2: one namespace per stage and kind.
enum { RSX_VK_FRAGMENT_UBO=0, RSX_VK_VERTEX_UBO=1, RSX_VK_FRAGMENT_TEXTURE=2, RSX_VK_VERTEX_TEXTURE=18 };
