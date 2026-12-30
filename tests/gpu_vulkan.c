// SPDX-License-Identifier: MIT
// Vulkan device for host tests of the GPU backend. Clear over fast: every
// command waits, everything stays in the general layout.
#include "gpu.h"
#include "rsx_spirv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
struct GpuImage { VkImage image; VkDeviceMemory memory; VkImageView view; GpuImageInfo info; VkFormat format; };
struct GpuProgram { VkShaderModule module; };
typedef struct { uint64_t key; VkPipeline pipeline; } Cached;
typedef struct {
    GpuDevice api;
    VkInstance instance; VkPhysicalDevice physical; VkDevice device; VkQueue queue; VkCommandPool pool; VkCommandBuffer cb;
    VkDescriptorSetLayout set_layout; VkPipelineLayout layout; VkDescriptorPool sets; VkQueryPool query;
    VkBuffer staging; VkDeviceMemory staging_memory; uint8_t *mapped; VkDeviceSize staging_size;
    VkSampler sampler; GpuImage *dummy;
    Cached cache[1024]; unsigned cached;
    uint64_t samples;
    int failed;
} Vk;
#define V(e) do { VkResult rc_=(e); if (rc_) { fprintf(stderr,"vulkan %d: %s\n",(int)rc_,#e); v->failed=1; } } while (0)
static uint32_t memory_type(Vk *v,uint32_t bits,VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties p; vkGetPhysicalDeviceMemoryProperties(v->physical,&p);
    for (uint32_t i=0;i<p.memoryTypeCount;i++) if (bits>>i&1 && (p.memoryTypes[i].propertyFlags&want)==want) return i;
    return 0;
}
static void begin(Vk *v) { V(vkResetCommandBuffer(v->cb,0)); V(vkBeginCommandBuffer(v->cb,&(VkCommandBufferBeginInfo){.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT})); }
static void end(Vk *v) {
    VkMemoryBarrier b={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT,.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(v->cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&b,0,0,0,0);
    V(vkEndCommandBuffer(v->cb));
    V(vkQueueSubmit(v->queue,1,&(VkSubmitInfo){.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&v->cb},0));
    V(vkQueueWaitIdle(v->queue));
}
static int staging(Vk *v,VkDeviceSize n) {
    if (n<=v->staging_size) return 1;
    if (v->staging) { vkDestroyBuffer(v->device,v->staging,0); vkFreeMemory(v->device,v->staging_memory,0); }
    v->staging_size=n<1<<20?1<<20:n*2;
    V(vkCreateBuffer(v->device,&(VkBufferCreateInfo){.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=v->staging_size,
        .usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT},0,&v->staging));
    VkMemoryRequirements r; vkGetBufferMemoryRequirements(v->device,v->staging,&r);
    V(vkAllocateMemory(v->device,&(VkMemoryAllocateInfo){.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=r.size,.memoryTypeIndex=memory_type(v,r.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)},0,&v->staging_memory));
    V(vkBindBufferMemory(v->device,v->staging,v->staging_memory,0));
    V(vkMapMemory(v->device,v->staging_memory,0,VK_WHOLE_SIZE,0,(void**)&v->mapped));
    return !v->failed;
}
static GpuImage *image(GpuDevice *d,const GpuImageInfo *in) {
    Vk *v=(Vk*)d;
    static const VkFormat formats[]={VK_FORMAT_R8G8B8A8_UNORM,VK_FORMAT_R16G16B16A16_SFLOAT,VK_FORMAT_R32G32B32A32_SFLOAT,VK_FORMAT_BC1_RGBA_UNORM_BLOCK,VK_FORMAT_BC2_UNORM_BLOCK,VK_FORMAT_BC3_UNORM_BLOCK,VK_FORMAT_D24_UNORM_S8_UINT};
    GpuImage *m=calloc(1,sizeof *m);
    int depth=in->format==GPU_D24S8,volume=in->depth>1;
    m->info=*in; m->format=formats[in->format];
    V(vkCreateImage(v->device,&(VkImageCreateInfo){.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.flags=in->cube?VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT:0,.imageType=volume?VK_IMAGE_TYPE_3D:VK_IMAGE_TYPE_2D,.format=m->format,
        .extent={in->width,in->height,in->depth?in->depth:1},.mipLevels=in->levels,.arrayLayers=in->cube?6:1,.samples=1,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|(in->render?depth?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT:0)},0,&m->image));
    VkMemoryRequirements r; vkGetImageMemoryRequirements(v->device,m->image,&r);
    V(vkAllocateMemory(v->device,&(VkMemoryAllocateInfo){.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=r.size,.memoryTypeIndex=memory_type(v,r.memoryTypeBits,0)},0,&m->memory));
    V(vkBindImageMemory(v->device,m->image,m->memory,0));
    VkImageAspectFlags aspect=depth?VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT:VK_IMAGE_ASPECT_COLOR_BIT;
    V(vkCreateImageView(v->device,&(VkImageViewCreateInfo){.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=m->image,.viewType=in->cube?VK_IMAGE_VIEW_TYPE_CUBE:volume?VK_IMAGE_VIEW_TYPE_3D:VK_IMAGE_VIEW_TYPE_2D,.format=m->format,
        .subresourceRange={aspect,0,in->levels,0,in->cube?6:1}},0,&m->view));
    begin(v);
    VkImageMemoryBarrier b={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.dstAccessMask=VK_ACCESS_MEMORY_WRITE_BIT,.newLayout=VK_IMAGE_LAYOUT_GENERAL,.image=m->image,.subresourceRange={aspect,0,in->levels,0,in->cube?6:1}};
    vkCmdPipelineBarrier(v->cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,0,0,0,1,&b);
    end(v);
    return m;
}
static void image_free(GpuDevice *d,GpuImage *m) { Vk *v=(Vk*)d; vkDestroyImageView(v->device,m->view,0); vkDestroyImage(v->device,m->image,0); vkFreeMemory(v->device,m->memory,0); free(m); }
static int transfer(Vk *v,GpuImage *m,unsigned level,unsigned slice,int to_image) {
    unsigned w=m->info.width>>level,h=m->info.height>>level,z=m->info.depth>>level;
    VkBufferImageCopy c={.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,slice,1},.imageExtent={w?w:1,h?h:1,z?z:1}};
    int depth=m->info.format==GPU_D24S8;
    if (depth) c.imageSubresource.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;
    begin(v);
    for (int k=0;k<1+depth;k++) {
        if (k) { c.imageSubresource.aspectMask=VK_IMAGE_ASPECT_STENCIL_BIT; c.bufferOffset=(VkDeviceSize)m->info.width*m->info.height*4; }
        if (to_image) vkCmdCopyBufferToImage(v->cb,v->staging,m->image,VK_IMAGE_LAYOUT_GENERAL,1,&c); else vkCmdCopyImageToBuffer(v->cb,m->image,VK_IMAGE_LAYOUT_GENERAL,v->staging,1,&c);
    }
    end(v);
    return !v->failed;
}
static int upload(GpuDevice *d,GpuImage *m,unsigned level,unsigned slice,const void *p,size_t n) {
    Vk *v=(Vk*)d;
    if (!staging(v,n*2)) return 0;
    memcpy(v->mapped,p,n);
    if (m->info.format==GPU_D24S8) for (size_t i=0;i<n/4;i++) v->mapped[n+i]=((const uint8_t*)p)[4*i+3];
    return transfer(v,m,level,slice,1);
}
static int download(GpuDevice *d,GpuImage *m,void *p,size_t n) {
    Vk *v=(Vk*)d;
    if (!staging(v,n*2) || !transfer(v,m,0,0,0)) return 0;
    memcpy(p,v->mapped,n);
    if (m->info.format==GPU_D24S8) for (size_t i=0;i<n/4;i++) ((uint8_t*)p)[4*i+3]=v->mapped[n+i];
    return 1;
}
static GpuProgram *program(GpuDevice *d,int fragment,const uint32_t *w,size_t n,const char **error) {
    Vk *v=(Vk*)d;
    if (getenv("SPIRV_VAL")) { // every generated module goes through the validator
        char path[64],cmd[128]; static unsigned k;
        snprintf(path,sizeof path,"%s/%s%u.spv",getenv("SPIRV_VAL"),fragment?"fp":"vp",k++);
        FILE *f=fopen(path,"wb");
        if (f) { fwrite(w,4,n,f); fclose(f); snprintf(cmd,sizeof cmd,"spirv-val --target-env vulkan1.0 %s",path); if (system(cmd)) { fprintf(stderr,"invalid SPIR-V: %s\n",path); *error="spirv-val"; v->failed=1; return NULL; } }
    }
    GpuProgram *p=calloc(1,sizeof *p);
    if (vkCreateShaderModule(v->device,&(VkShaderModuleCreateInfo){.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=n*4,.pCode=w},0,&p->module)) { free(p); *error="shader module"; return NULL; }
    return p;
}
static void program_free(GpuDevice *d,GpuProgram *p) { vkDestroyShaderModule(((Vk*)d)->device,p->module,0); free(p); }
static int clear(GpuDevice *d,GpuImage *m,const unsigned b[4],unsigned mask,const float color[4],uint32_t depth,unsigned stencil) {
    Vk *v=(Vk*)d;
    int is_depth=m->info.format==GPU_D24S8;
    VkRenderingAttachmentInfo a={.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,.imageView=m->view,.imageLayout=VK_IMAGE_LAYOUT_GENERAL,.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD,.storeOp=VK_ATTACHMENT_STORE_OP_STORE};
    VkRect2D area={{(int)b[0],(int)b[1]},{b[2]-b[0],b[3]-b[1]}};
    if (!is_depth && mask!=15) { // partial channels: read, change, write
        size_t n=(size_t)m->info.width*m->info.height*4;
        uint8_t *p=malloc(n);
        download(d,m,p,n);
        for (unsigned y=b[1];y<b[3];y++) for (unsigned x=b[0];x<b[2];x++) for (unsigned i=0;i<4;i++) if (mask>>i&1) p[4*(y*m->info.width+x)+i]=(uint8_t)(color[i]*255+.5f);
        int ok=upload(d,m,0,0,p,n);
        free(p);
        return ok;
    }
    begin(v);
    vkCmdBeginRendering(v->cb,&(VkRenderingInfo){.sType=VK_STRUCTURE_TYPE_RENDERING_INFO,.renderArea=area,.layerCount=1,.colorAttachmentCount=!is_depth,.pColorAttachments=&a,.pDepthAttachment=is_depth?&a:0,.pStencilAttachment=is_depth?&a:0});
    VkClearAttachment c={.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT};
    if (is_depth) { c.aspectMask=(mask&1?VK_IMAGE_ASPECT_DEPTH_BIT:0)|(mask&2?VK_IMAGE_ASPECT_STENCIL_BIT:0); c.clearValue.depthStencil=(VkClearDepthStencilValue){(float)((double)depth/0xffffff),stencil}; }
    else memcpy(c.clearValue.color.float32,color,16);
    vkCmdClearAttachments(v->cb,1,&c,1,&(VkClearRect){area,0,1});
    vkCmdEndRendering(v->cb);
    end(v);
    return !v->failed;
}
static const VkCompareOp compare[]={VK_COMPARE_OP_NEVER,VK_COMPARE_OP_LESS,VK_COMPARE_OP_EQUAL,VK_COMPARE_OP_LESS_OR_EQUAL,VK_COMPARE_OP_GREATER,VK_COMPARE_OP_NOT_EQUAL,VK_COMPARE_OP_GREATER_OR_EQUAL,VK_COMPARE_OP_ALWAYS};
static VkStencilOpState stencil(const GpuStencil *s) {
    static const VkStencilOp op[]={VK_STENCIL_OP_KEEP,VK_STENCIL_OP_ZERO,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_INCREMENT_AND_CLAMP,VK_STENCIL_OP_DECREMENT_AND_CLAMP,VK_STENCIL_OP_INVERT,VK_STENCIL_OP_INCREMENT_AND_WRAP,VK_STENCIL_OP_DECREMENT_AND_WRAP};
    return (VkStencilOpState){op[s->fail],op[s->pass],op[s->depth_fail],compare[s->function],s->compare_mask,s->mask,s->reference};
}
static VkPipeline pipeline(Vk *v,const GpuDraw *d) {
    struct { GpuProgram *a,*b; VkFormat f[5]; uint8_t s[16]; GpuStencil st[2]; GpuBlend bl[4]; float c[6]; uint32_t at; } k;
    memset(&k,0,sizeof k);
    k.a=d->vertex; k.b=d->fragment;
    for (unsigned i=0;i<4;i++) k.f[i]=d->color[i]?d->color[i]->format:0;
    k.f[4]=d->depth?d->depth->format:0;
    memcpy(k.s,&d->depth_test,offsetof(GpuDraw,count_samples)-offsetof(GpuDraw,depth_test)); k.s[15]=(uint8_t)(d->topology|(unsigned)d->logic<<3);
    memcpy(k.st,d->stencil,sizeof k.st); memcpy(k.bl,d->blend,sizeof k.bl); memcpy(k.c,d->constant,16); k.c[4]=d->bias_factor; k.c[5]=d->bias_units; k.at=d->attributes;
    uint64_t h=1469598103934665603u;
    for (size_t i=0;i<sizeof k;i++) h=(h^((uint8_t*)&k)[i])*1099511628211u;
    for (unsigned i=0;i<v->cached;i++) if (v->cache[i].key==h) return v->cache[i].pipeline;
    VkVertexInputAttributeDescription at[16]; unsigned n=0;
    for (unsigned i=0;i<16;i++) if (d->attributes>>i&1) { at[n]=(VkVertexInputAttributeDescription){i,0,VK_FORMAT_R32G32B32A32_SFLOAT,16*n}; ++n; }
    static const VkBlendFactor bf[]={VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_SRC_COLOR,VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_FACTOR_DST_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
        VK_BLEND_FACTOR_DST_COLOR,VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,VK_BLEND_FACTOR_SRC_ALPHA_SATURATE,VK_BLEND_FACTOR_CONSTANT_COLOR,VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR,VK_BLEND_FACTOR_CONSTANT_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA};
    static const VkBlendOp bo[]={VK_BLEND_OP_ADD,VK_BLEND_OP_SUBTRACT,VK_BLEND_OP_REVERSE_SUBTRACT,VK_BLEND_OP_MIN,VK_BLEND_OP_MAX};
    VkPipelineColorBlendAttachmentState ba[4]; VkFormat cf[4]; unsigned colors=0;
    for (unsigned i=0;i<4;i++) { const GpuBlend *b=d->blend+i; ba[i]=(VkPipelineColorBlendAttachmentState){b->enable,bf[b->source],bf[b->destination],bo[b->color_op],bf[b->source_alpha],bf[b->destination_alpha],bo[b->alpha_op],b->mask}; cf[i]=k.f[i]; if (k.f[i]) colors=i+1; }
    VkPipelineShaderStageCreateInfo stage[2]={{.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.module=d->vertex->module,.pName="main"},{.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.module=d->fragment->module,.pName="main"}};
    static const VkPrimitiveTopology topology[]={VK_PRIMITIVE_TOPOLOGY_POINT_LIST,VK_PRIMITIVE_TOPOLOGY_LINE_LIST,VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    static const VkDynamicState dynamic[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkFormat zf=k.f[4];
    VkPipelineRenderingCreateInfo ri={.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,.colorAttachmentCount=colors,.pColorAttachmentFormats=cf,.depthAttachmentFormat=zf,.stencilAttachmentFormat=zf};
    VkPipelineColorBlendStateCreateInfo cb={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,.logicOpEnable=d->logic!=0,.logicOp=d->logic?(VkLogicOp)(d->logic-1):VK_LOGIC_OP_COPY,.attachmentCount=colors,.pAttachments=ba};
    memcpy(cb.blendConstants,d->constant,16);
    VkPipeline p=0;
    V(vkCreateGraphicsPipelines(v->device,0,1,&(VkGraphicsPipelineCreateInfo){.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.pNext=&ri,.stageCount=2,.pStages=stage,
        .pVertexInputState=&(VkPipelineVertexInputStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,.vertexBindingDescriptionCount=1,.pVertexBindingDescriptions=&(VkVertexInputBindingDescription){0,d->stride,0},.vertexAttributeDescriptionCount=n,.pVertexAttributeDescriptions=at},
        .pInputAssemblyState=&(VkPipelineInputAssemblyStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,.topology=topology[d->topology]},
        .pViewportState=&(VkPipelineViewportStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,.viewportCount=1,.scissorCount=1},
        .pRasterizationState=&(VkPipelineRasterizationStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,.depthClampEnable=d->depth_clamp,.cullMode=(d->cull_front?VK_CULL_MODE_FRONT_BIT:0)|(d->cull_back?VK_CULL_MODE_BACK_BIT:0),
            .frontFace=d->front_ccw?VK_FRONT_FACE_COUNTER_CLOCKWISE:VK_FRONT_FACE_CLOCKWISE,.depthBiasEnable=d->bias,.depthBiasConstantFactor=d->bias_units,.depthBiasSlopeFactor=d->bias_factor,.lineWidth=d->line_width},
        .pMultisampleState=&(VkPipelineMultisampleStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,.rasterizationSamples=1},
        .pDepthStencilState=&(VkPipelineDepthStencilStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,.depthTestEnable=d->depth_test,.depthWriteEnable=d->depth_write,.depthCompareOp=compare[d->depth_function],.stencilTestEnable=d->stencil_test,.front=stencil(d->stencil),.back=stencil(d->stencil+1)},
        .pColorBlendState=&cb,.pDynamicState=&(VkPipelineDynamicStateCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,.dynamicStateCount=2,.pDynamicStates=dynamic},.layout=v->layout},0,&p));
    if (v->cached<1024) v->cache[v->cached++]=(Cached){h,p};
    return p;
}
static VkSampler sampler(Vk *v,const GpuSampler *s) {
    static const VkSamplerAddressMode w[]={VK_SAMPLER_ADDRESS_MODE_REPEAT,VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE};
    VkSamplerCustomBorderColorCreateInfoEXT border={.sType=VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT,.format=VK_FORMAT_UNDEFINED};
    memcpy(border.customBorderColor.float32,s->border,16);
    int custom=s->wrap[0]==GPU_WRAP_BORDER || s->wrap[1]==GPU_WRAP_BORDER || s->wrap[2]==GPU_WRAP_BORDER;
    VkSampler o=0;
    V(vkCreateSampler(v->device,&(VkSamplerCreateInfo){.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,.pNext=custom?&border:0,.magFilter=s->mag_linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST,.minFilter=s->min_linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST,
        .mipmapMode=s->mip==2?VK_SAMPLER_MIPMAP_MODE_LINEAR:VK_SAMPLER_MIPMAP_MODE_NEAREST,.addressModeU=w[s->wrap[0]],.addressModeV=w[s->wrap[1]],.addressModeW=w[s->wrap[2]],.mipLodBias=s->bias,.minLod=s->mip?s->min_lod:0,.maxLod=s->mip?s->max_lod:.25f,
        .borderColor=custom?VK_BORDER_COLOR_FLOAT_CUSTOM_EXT:VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK},0,&o));
    return o;
}
static int draw(GpuDevice *g,const GpuDraw *d) {
    Vk *v=(Vk*)g;
    size_t u0=0,u1=(d->uniform_size[0]+255)&~(size_t)255,vb=u1+sizeof(RsxFragmentUniform)+255,ib; vb&=~(size_t)255;
    ib=(vb+(size_t)d->stride*d->vertex_count+255)&~(size_t)255;
    if (!staging(v,ib+4*(size_t)d->index_count)) return 0;
    memcpy(v->mapped+u0,d->uniform[0],d->uniform_size[0]); memcpy(v->mapped+u1,d->uniform[1],d->uniform_size[1]);
    memcpy(v->mapped+vb,d->vertices,(size_t)d->stride*d->vertex_count); memcpy(v->mapped+ib,d->indices,4*(size_t)d->index_count);
    VkPipeline p=pipeline(v,d);
    if (v->failed) return 0;
    V(vkResetDescriptorPool(v->device,v->sets,0));
    VkDescriptorSet set;
    V(vkAllocateDescriptorSets(v->device,&(VkDescriptorSetAllocateInfo){.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,.descriptorPool=v->sets,.descriptorSetCount=1,.pSetLayouts=&v->set_layout},&set));
    VkDescriptorBufferInfo bi[2]={{v->staging,u1,sizeof(RsxFragmentUniform)},{v->staging,u0,sizeof(RsxVertexUniform)}};
    VkDescriptorImageInfo ii[20]; VkWriteDescriptorSet w[22]; VkSampler made[20]; unsigned n=0,k=0;
    for (unsigned i=0;i<2;i++) w[n++]=(VkWriteDescriptorSet){.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.dstBinding=i,.descriptorCount=1,.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,.pBufferInfo=bi+i};
    for (unsigned i=0;i<20;i++) {
        GpuImage *m=i<16?d->texture[i]:d->vertex_texture[i-16];
        if (!m) continue;
        made[k]=sampler(v,i<16?d->sampler+i:d->vertex_sampler+i-16);
        ii[k]=(VkDescriptorImageInfo){made[k],m->view,VK_IMAGE_LAYOUT_GENERAL};
        w[n++]=(VkWriteDescriptorSet){.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.dstBinding=2+i,.descriptorCount=1,.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,.pImageInfo=ii+k++};
    }
    vkUpdateDescriptorSets(v->device,n,w,0,0);
    VkRenderingAttachmentInfo a[4],z={.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,.imageLayout=VK_IMAGE_LAYOUT_GENERAL,.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD,.storeOp=VK_ATTACHMENT_STORE_OP_STORE};
    unsigned colors=0;
    for (unsigned i=0;i<4;i++) { a[i]=z; a[i].imageView=d->color[i]?d->color[i]->view:0; if (d->color[i]) colors=i+1; }
    if (d->depth) z.imageView=d->depth->view;
    begin(v);
    if (d->count_samples) vkCmdResetQueryPool(v->cb,v->query,0,1);
    VkRect2D full={{0,0},{d->width,d->height}};
    vkCmdBeginRendering(v->cb,&(VkRenderingInfo){.sType=VK_STRUCTURE_TYPE_RENDERING_INFO,.renderArea=full,.layerCount=1,.colorAttachmentCount=colors,.pColorAttachments=a,.pDepthAttachment=d->depth?&z:0,.pStencilAttachment=d->depth?&z:0});
    vkCmdBindPipeline(v->cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p);
    vkCmdBindDescriptorSets(v->cb,VK_PIPELINE_BIND_POINT_GRAPHICS,v->layout,0,1,&set,0,0);
    vkCmdSetViewport(v->cb,0,1,&(VkViewport){0,0,(float)d->width,(float)d->height,0,1});
    vkCmdSetScissor(v->cb,0,1,&(VkRect2D){{(int)d->box[0],(int)d->box[1]},{d->box[2]-d->box[0],d->box[3]-d->box[1]}});
    vkCmdBindVertexBuffers(v->cb,0,1,&v->staging,&(VkDeviceSize){vb});
    vkCmdBindIndexBuffer(v->cb,v->staging,ib,VK_INDEX_TYPE_UINT32);
    if (d->count_samples) vkCmdBeginQuery(v->cb,v->query,0,VK_QUERY_CONTROL_PRECISE_BIT);
    vkCmdDrawIndexed(v->cb,d->index_count,1,0,0,0);
    if (d->count_samples) vkCmdEndQuery(v->cb,v->query,0);
    vkCmdEndRendering(v->cb);
    end(v);
    if (d->count_samples) { uint64_t q=0; V(vkGetQueryPoolResults(v->device,v->query,0,1,8,&q,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT)); v->samples+=q; }
    while (k) vkDestroySampler(v->device,made[--k],0);
    return !v->failed;
}
static int finish(GpuDevice *d,uint64_t *samples) { Vk *v=(Vk*)d; *samples+=v->samples; v->samples=0; return !v->failed; }
// Screen of the tests: three images in turn, handed to a function after each frame.
void (*gpu_vulkan_screen)(const uint8_t *rgba,unsigned w,unsigned h);
static struct { GpuImage *image[3],*frame; unsigned count,next,width,height; uint8_t *pixels; } screen;
static int open_screen(GpuDevice *d,void *window,unsigned w,unsigned h,unsigned buffers) {
    (void)window;
    screen.width=w; screen.height=h; screen.count=buffers>3?3:buffers<2?2:buffers; screen.pixels=realloc(screen.pixels,(size_t)w*h*4);
    for (unsigned i=0;i<screen.count;i++) if (!(screen.image[i]=image(d,&(GpuImageInfo){GPU_RGBA8,w,h,1,1,0,1}))) return 0;
    return 1;
}
static int present(GpuDevice *d,const GpuPresent *f) {
    Vk *v=(Vk*)d;
    GpuImage *from=f->image,*to=screen.image[screen.next++%screen.count];
    if (!from) {
        if (screen.frame && (screen.frame->info.width!=f->width || screen.frame->info.height!=f->height)) { image_free(d,screen.frame); screen.frame=NULL; }
        if (!screen.frame) screen.frame=image(d,&(GpuImageInfo){GPU_RGBA8,f->width,f->height,1,1,0,0});
        uint8_t *p=malloc((size_t)f->width*f->height*4);
        for (unsigned y=0;y<f->height;y++) for (unsigned x=0;x<f->width;x++) { const uint8_t *in=f->pixels+y*f->pitch+4*x; uint8_t *o=p+4*((size_t)y*f->width+x); if (f->guest) { o[0]=in[1]; o[1]=in[2]; o[2]=in[3]; o[3]=255; } else memcpy(o,in,4); }
        upload(d,from=screen.frame,0,0,p,(size_t)f->width*f->height*4);
        free(p);
    }
    begin(v);
    VkClearColorValue black={.float32={0,0,0,1}}; VkImageSubresourceRange all={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdClearColorImage(v->cb,to->image,VK_IMAGE_LAYOUT_GENERAL,&black,1,&all);
    vkCmdPipelineBarrier(v->cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&(VkMemoryBarrier){.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT,.dstAccessMask=VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT},0,0,0,0);
    VkImageBlit b={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.srcOffsets={{0,0,0},{(int32_t)f->width,(int32_t)f->height,1}},.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.dstOffsets={{(int32_t)f->left,(int32_t)f->top,0},{(int32_t)f->right,(int32_t)f->bottom,1}}};
    vkCmdBlitImage(v->cb,from->image,VK_IMAGE_LAYOUT_GENERAL,to->image,VK_IMAGE_LAYOUT_GENERAL,1,&b,f->linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST);
    end(v);
    if (gpu_vulkan_screen) { if (!download(d,to,screen.pixels,(size_t)screen.width*screen.height*4)) return 0; gpu_vulkan_screen(screen.pixels,screen.width,screen.height); }
    return !v->failed;
}
static void destroy(GpuDevice *d) {
    for (unsigned i=0;i<3;i++) if (screen.image[i]) { image_free(d,screen.image[i]); screen.image[i]=NULL; }
    if (screen.frame) { image_free(d,screen.frame); screen.frame=NULL; }
    Vk *v=(Vk*)d;
    for (unsigned i=0;i<v->cached;i++) vkDestroyPipeline(v->device,v->cache[i].pipeline,0);
    vkDestroyDevice(v->device,0); vkDestroyInstance(v->instance,0); free(v);
}
static VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT s,VkDebugUtilsMessageTypeFlagsEXT t,const VkDebugUtilsMessengerCallbackDataEXT *m,void *u) { (void)t; if (s>=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) { fprintf(stderr,"%s\n",m->pMessage); ((Vk*)u)->failed=1; } return 0; }
GpuDevice *gpu_vulkan_create(void) {
    Vk *v=calloc(1,sizeof *v);
    int validate=getenv("VK_VALIDATE")!=NULL;
    const char *layer="VK_LAYER_KHRONOS_validation",*ext="VK_EXT_debug_utils";
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=VK_API_VERSION_1_3};
    VkDebugUtilsMessengerCreateInfoEXT dbg={.sType=VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,.pfnUserCallback=message,.pUserData=v};
    if (vkCreateInstance(&(VkInstanceCreateInfo){.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pNext=validate?&dbg:0,.pApplicationInfo=&app,.enabledLayerCount=validate,.ppEnabledLayerNames=&layer,.enabledExtensionCount=validate,.ppEnabledExtensionNames=&ext},0,&v->instance)) { free(v); return NULL; }
    uint32_t n=1;
    vkEnumeratePhysicalDevices(v->instance,&n,&v->physical);
    if (!n) { vkDestroyInstance(v->instance,0); free(v); return NULL; }
    float one=1;
    VkPhysicalDeviceCustomBorderColorFeaturesEXT bc={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT,.customBorderColors=1,.customBorderColorWithoutFormat=1};
    VkPhysicalDeviceVulkan12Features f12={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,.pNext=&bc,.samplerMirrorClampToEdge=1};
    VkPhysicalDeviceVulkan13Features f13={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,.pNext=&f12,.dynamicRendering=1};
    VkPhysicalDeviceFeatures f={.independentBlend=1,.depthClamp=1,.occlusionQueryPrecise=1,.textureCompressionBC=1,.largePoints=1,.logicOp=1};
    const char *de="VK_EXT_custom_border_color";
    V(vkCreateDevice(v->physical,&(VkDeviceCreateInfo){.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.pNext=&f13,.queueCreateInfoCount=1,.pQueueCreateInfos=&(VkDeviceQueueCreateInfo){.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueCount=1,.pQueuePriorities=&one},.pEnabledFeatures=&f,.enabledExtensionCount=1,.ppEnabledExtensionNames=&de},0,&v->device));
    if (v->failed) { free(v); return NULL; }
    vkGetDeviceQueue(v->device,0,0,&v->queue);
    V(vkCreateCommandPool(v->device,&(VkCommandPoolCreateInfo){.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT},0,&v->pool));
    V(vkAllocateCommandBuffers(v->device,&(VkCommandBufferAllocateInfo){.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=v->pool,.commandBufferCount=1},&v->cb));
    VkDescriptorSetLayoutBinding b[22]; VkDescriptorBindingFlags bf[22];
    for (unsigned i=0;i<22;i++) { b[i]=(VkDescriptorSetLayoutBinding){i,i<2?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_ALL_GRAPHICS,0}; bf[i]=0; }
    (void)bf;
    V(vkCreateDescriptorSetLayout(v->device,&(VkDescriptorSetLayoutCreateInfo){.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,.bindingCount=22,.pBindings=b},0,&v->set_layout));
    V(vkCreatePipelineLayout(v->device,&(VkPipelineLayoutCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,.setLayoutCount=1,.pSetLayouts=&v->set_layout},0,&v->layout));
    VkDescriptorPoolSize ps[2]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,2},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,20}};
    V(vkCreateDescriptorPool(v->device,&(VkDescriptorPoolCreateInfo){.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,.maxSets=1,.poolSizeCount=2,.pPoolSizes=ps},0,&v->sets));
    V(vkCreateQueryPool(v->device,&(VkQueryPoolCreateInfo){.sType=VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,.queryType=VK_QUERY_TYPE_OCCLUSION,.queryCount=1},0,&v->query));
    v->api=(GpuDevice){"Vulkan (host test)",1,image,image_free,upload,download,program,program_free,clear,draw,finish,open_screen,present,destroy};
    return &v->api;
}
