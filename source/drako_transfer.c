// SPDX-License-Identifier: MIT
#include "drako_transfer.h"
#include <drako3d.h>
#include <string.h>

int drako_transfer_words(const uint32_t *input, uint32_t *output, size_t count) {
    if (!input || !output || !count || count > DK_MEMBLOCK_ALIGNMENT / sizeof(*input))
        return 0;
    const uint32_t bytes = (uint32_t)(count * sizeof(*input));
    int ok = 0;
    DkDevice device = NULL;
    DkQueue queue = NULL;
    DkMemBlock src = NULL, dst = NULL, commands = NULL;
    DkCmdBuf buffer = NULL;

    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    device = dkDeviceCreate(&dm);
    if (!device) goto done;

    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, device);
    queue = dkQueueCreate(&qm);
    if (!queue || dkQueueIsInErrorState(queue)) goto done;

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, device, DK_MEMBLOCK_ALIGNMENT);
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached;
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
    commands = dkMemBlockCreate(&mm);
    if (!commands) goto done;

    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, device);
    buffer = dkCmdBufCreate(&cm);
    if (!buffer) goto done;
    dkCmdBufAddMemory(buffer, commands, 0, DK_MEMBLOCK_ALIGNMENT);
    dkCmdBufCopyBuffer(buffer, sg, dg, bytes);
    const DkCmdList list = dkCmdBufFinishList(buffer);
    if (!list) goto done;
    dkQueueSubmitCommands(queue, list);
    dkQueueWaitIdle(queue);
    if (dkQueueIsInErrorState(queue)) goto done;

    memcpy(output, d, bytes);
    ok = 1;

done:
    if (queue) dkQueueDestroy(queue);
    if (buffer) dkCmdBufDestroy(buffer);
    if (commands) dkMemBlockDestroy(commands);
    if (dst) dkMemBlockDestroy(dst);
    if (src) dkMemBlockDestroy(src);
    if (device) dkDeviceDestroy(device);
    return ok;
}

int drako_transfer_selftest(void) {
    uint32_t input[64], output[64] = {0};
    for (size_t i = 0; i < 64; ++i)
        input[i] = 0x13572468u ^ (uint32_t)(i * 3);
    return drako_transfer_words(input, output, 64) &&
           memcmp(input, output, sizeof(input)) == 0;
}
