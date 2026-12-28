// SPDX-License-Identifier: MIT
#ifdef PS3NX2_DRAKO3D
#include <switch.h>
#include <drako3d.h>
#include <string.h>
#include "drako_transfer.h"
extern void ps3_trace(const char *, unsigned);
enum { W = 1280, H = 720, CMD = 256 * 1024 };
static int failed;
static void debug(void *u, const char *ctx, DkResult rc, const char *msg) {
    (void)u;
    if (rc != DkResult_Success) failed = 1;
    ps3_trace(ctx ? ctx : "GPU", rc);
    if (msg) ps3_trace(msg, rc);
}

#ifdef PS3NX2_SHADERS
#include "triangle_data.h"
static int load_stage(DkDevice dev, DkMemBlock *mem, DkShader *shader,
                      const unsigned char *data, size_t size, DkStage stage) {
    uint32_t header[6];
    if (size < sizeof header || size > 16777216) return 0;
    memcpy(header, data, sizeof header);
    uint32_t ctrl = header[2], code = header[3];
    if (header[0] != 0x48534b44 || header[1] != 24 || ctrl < 88 || ctrl > size ||
        !code || code != size-ctrl || ((ctrl|code)&255) || header[5] != 1 ||
        header[4] < 24 || header[4] > ctrl-64) return 0;
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, dev, (code+DK_SHADER_CODE_UNUSABLE_SIZE+4095u)&~4095u);
    m.flags |= DkMemBlockFlags_Code;
    *mem = dkMemBlockCreate(&m);
    if (!*mem || !dkMemBlockGetCpuAddr(*mem)) return 0;
    memcpy(dkMemBlockGetCpuAddr(*mem), data+ctrl, code);
    DkShaderMaker sm;
    dkShaderMakerDefaults(&sm, *mem, 0);
    sm.control = data;
    dkShaderInitialize(shader, &sm);
    return dkShaderIsValid(shader) && dkShaderGetStage(shader) == stage;
}
#endif

int ps3_present(void) {
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dm.cbDebug = debug;
    failed = 0;
    int submitted = 0;
    DkDevice dev = dkDeviceCreate(&dm);
    if (!dev) return 0;
    DkQueue q = NULL;
    DkSwapchain swap = NULL;
    DkCmdBuf cb = NULL;
    DkMemBlock mem[5] = {0};
    DkImage images[2];
    const DkImage *ptrs[] = {&images[0], &images[1]};
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm,dev);
    ps3_trace("BEGIN graphics queue",0);
    q = dkQueueCreate(&qm);
    if (!q || failed) goto done;
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm,dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0]=W; lm.dimensions[1]=H;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout,&lm);
    uint64_t size = dkImageLayoutGetSize(&layout);
    if (!size || size > 32*1024*1024 || failed) goto done;
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm,dev,(size+4095)&~4095ULL);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    for (int i=0;i<2;i++) {
        mem[i]=dkMemBlockCreate(&mm);
        if (!mem[i]) goto done;
        dkImageInitialize(&images[i],&layout,mem[i],0);
    }
    ps3_trace("BEGIN native window",0);
    NWindow *win = nwindowGetDefault();
    if (!win || failed) goto done;
    DkSwapchainMaker sw;
    dkSwapchainMakerDefaults(&sw,dev,win,ptrs,2);
    ps3_trace("BEGIN swapchain",0);
    swap = dkSwapchainCreate(&sw);
    if (!swap || failed) goto done;
    dkMemBlockMakerDefaults(&mm,dev,CMD);
    mem[2]=dkMemBlockCreate(&mm);
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm,dev);
    cb = dkCmdBufCreate(&cm);
    if (!cb || !mem[2]) goto done;
    dkCmdBufAddMemory(cb,mem[2],0,CMD);
#ifdef PS3NX2_SHADERS
    DkShader vs,fs;
    ps3_trace("BEGIN UAM2 shader load",0);
    if (!load_stage(dev,&mem[3],&vs,vert,sizeof vert,DkStage_Vertex) ||
        !load_stage(dev,&mem[4],&fs,frag,sizeof frag,DkStage_Fragment)) goto done;
#endif
    ps3_trace("BEGIN acquire",0);
    int slot = dkQueueAcquireImage(q,swap);
    if (slot<0 || slot>=2 || failed) goto done;
    DkImageView view;
    dkImageViewDefaults(&view,&images[slot]);
    dkCmdBufBindRenderTarget(cb,&view,NULL);
    DkScissor rect = {0,0,W,H};
    dkCmdBufSetScissors(cb,0,&rect,1);
    dkCmdBufClearColorFloat(cb,0,DkColorMask_RGBA,0.035f,0.055f,0.14f,1);
#ifdef PS3NX2_SHADERS
    ps3_trace("BEGIN triangle draw",0);
    DkViewport vp = {0,0,W,H,0,1};
    dkCmdBufSetViewports(cb,0,&vp,1);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    dkCmdBufBindRasterizerState(cb,&rs);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = ds.depthWriteEnable = 0;
    dkCmdBufBindDepthStencilState(cb,&ds);
    DkColorState color;
    dkColorStateDefaults(&color);
    dkCmdBufBindColorState(cb,&color);
    DkColorWriteState write;
    dkColorWriteStateDefaults(&write);
    dkCmdBufBindColorWriteState(cb,&write);
    const DkShader *stages[] = {&vs,&fs};
    dkCmdBufBindShaders(cb,DkStageFlag_GraphicsMask,stages,2);
    dkCmdBufDraw(cb,DkPrimitive_Triangles,3,1,0,0);
#else
    ps3_trace("BEGIN color bars",0);
    for (unsigned i=0;i<3;i++) {
        rect = (DkScissor){260+260*i,140,240,440};
        dkCmdBufSetScissors(cb,0,&rect,1);
        dkCmdBufClearColorFloat(cb,0,DkColorMask_RGBA,0.1f+0.44f*i,i?0.25f:0.92f,i==2?0.5f:1,1);
    }
#endif
    DkCmdList list=dkCmdBufFinishList(cb);
    if (!list || failed) goto done;
    ps3_trace("BEGIN submit",0);
    dkQueueSubmitCommands(q,list);
    if (failed || dkQueueIsInErrorState(q)) goto done;
    ps3_trace("BEGIN present",0);
    dkQueuePresentImage(q,swap,slot);
    dkQueueWaitIdle(q);
    if (failed || dkQueueIsInErrorState(q)) goto done;
    ps3_trace("Present returned; verify visually",0);
    submitted=1;
    for (int i=0;i<60 && appletMainLoop();i++) svcSleepThread(100000000);
done:
    ps3_trace("BEGIN display cleanup",0);
    if (q) dkQueueWaitIdle(q);
    if (swap) dkSwapchainDestroy(swap);
    if (cb) dkCmdBufDestroy(cb);
    if (q) dkQueueDestroy(q);
    for (int i=4;i>=0;i--) if (mem[i]) dkMemBlockDestroy(mem[i]);
    dkDeviceDestroy(dev);
    return submitted && !failed;
}
#endif
