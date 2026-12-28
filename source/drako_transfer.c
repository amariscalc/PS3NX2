// SPDX-License-Identifier: MIT
#include "drako_transfer.h"
#include <drako3d.h>
#include <string.h>

extern void ps3_trace(const char *, unsigned);

static void report(void *data, const char *context, DkResult result, const char *message) {
    (void)data;
    ps3_trace(context ? context : "Drako3D", (unsigned)result);
    if (message) ps3_trace(message, (unsigned)result);
}

int drako_transfer_words(const uint32_t *input, uint32_t *output, size_t count) {
    if (!input || !output || !count || count > 16384)
        return 0;
    const uint32_t bytes = (uint32_t)(count * sizeof(*input));
    const uint32_t capacity = (bytes + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1);
    int ok = 0;
    DkDevice device = NULL;
    DkQueue queue = NULL;
    DkMemBlock src = NULL, dst = NULL, commands = NULL;
    DkCmdBuf buffer = NULL;

    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dm.cbDebug = report;
    ps3_trace("BEGIN device", 0);
    device = dkDeviceCreate(&dm);
    if (!device) goto done;

    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, device);
    ps3_trace("BEGIN queue", 0);
    queue = dkQueueCreate(&qm);
    if (!queue || dkQueueIsInErrorState(queue)) goto done;

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, device, capacity);
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached;
    ps3_trace("BEGIN buffers", 0);
    src = dkMemBlockCreate(&mm);
    dst = dkMemBlockCreate(&mm);
    if (!src || !dst) goto done;
    void *s = dkMemBlockGetCpuAddr(src);
    void *d = dkMemBlockGetCpuAddr(dst);
    const DkGpuAddr sg = dkMemBlockGetGpuAddr(src), dg = dkMemBlockGetGpuAddr(dst);
    if (!s || !d || sg == DK_GPU_ADDR_INVALID || dg == DK_GPU_ADDR_INVALID)
        goto done;

    memcpy(s, input, bytes);
    memset(d, 0, bytes);

    dkMemBlockMakerDefaults(&mm, device, DK_MEMBLOCK_ALIGNMENT);
    ps3_trace("BEGIN command memory", 0);
    commands = dkMemBlockCreate(&mm);
    if (!commands) goto done;

    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, device);
    buffer = dkCmdBufCreate(&cm);
    if (!buffer) goto done;
    dkCmdBufAddMemory(buffer, commands, 0, DK_MEMBLOCK_ALIGNMENT);
    ps3_trace("BEGIN encode copy", 0);
    dkCmdBufCopyBuffer(buffer, sg, dg, bytes);
    const DkCmdList list = dkCmdBufFinishList(buffer);
    if (!list) goto done;
    ps3_trace("BEGIN submit", 0);
    dkQueueSubmitCommands(queue, list);
    ps3_trace("BEGIN wait", 0);
    dkQueueWaitIdle(queue);
    if (dkQueueIsInErrorState(queue)) goto done;

    ps3_trace("BEGIN readback", 0);
    memcpy(output, d, bytes);
    ok = 1;

done:
    ps3_trace("BEGIN cleanup", 0);
    if (queue) dkQueueDestroy(queue);
    if (buffer) dkCmdBufDestroy(buffer);
    if (commands) dkMemBlockDestroy(commands);
    if (dst) dkMemBlockDestroy(dst);
    if (src) dkMemBlockDestroy(src);
    if (device) dkDeviceDestroy(device);
    return ok;
}

int drako_transfer_selftest(void) {
    static uint32_t input[16384], output[16384];
    for (size_t i = 0; i < 16384; ++i)
        input[i] = 0x13572468u ^ (uint32_t)(i * 3);
    return drako_transfer_words(input, output, 16384) &&
           memcmp(input, output, sizeof(input)) == 0;
}
