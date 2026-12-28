// SPDX-License-Identifier: MIT
#include "uam2_shader.h"
#include <uam2rt.h>
#include <stdio.h>
#include <stdlib.h>

// SPIR-V 1.0: layout(local_size_x=1, local_size_y=1, local_size_z=1)
// in; void main() {}. Fixed synthetic module; no game or firmware assets.
static const uint32_t compute_shader[] = {
    0x07230203, 0x00010000, 0, 5, 0,
    0x00020011, 1,                          // OpCapability Shader
    0x0003000e, 0, 1,                       // OpMemoryModel Logical GLSL450
    0x0005000f, 5, 3, 0x6e69616d, 0,       // OpEntryPoint GLCompute %3 "main"
    0x00060010, 3, 17, 1, 1, 1,             // OpExecutionMode %3 LocalSize 1 1 1
    0x00020013, 1,                          // OpTypeVoid %1
    0x00030021, 2, 1,                       // OpTypeFunction %2 %1
    0x00050036, 1, 3, 0, 2,                 // OpFunction %1 %3 None %2
    0x000200f8, 4,                          // OpLabel %4
    0x000100fd,                             // OpReturn
    0x00010038                              // OpFunctionEnd
};

int ps3nx2_uam2_compute_test(size_t *compiled_size) {
    if (!compiled_size) return 0;
    *compiled_size = 0;
    if (!uam2rt_init()) return 0;

    size_t size = 0;
    char *log = NULL;
    void *dksh = uam2rt_compile_spirv(
        compute_shader, sizeof(compute_shader) / sizeof(compute_shader[0]),
        Uam2rtStage_Compute, "main", NULL, 0, &size, &log);
    const int ok = ps3nx2_dksh_compute_layout(dksh, size);
    if (ok) *compiled_size = size;
    else if (log) fprintf(stderr, "UAM2: %s\n", log);
    free(log);
    free(dksh);
    uam2rt_exit();
    return ok;
}
