#include "geometry.h"
#include "native.h"
#include <vulkan/vulkan.h>
#define REQUIRE TEST
#define CHECK(call)                                                            \
  do {                                                                         \
    VkResult result = (call);                                                  \
    if (result != VK_SUCCESS) {                                                \
      VK_LOG("pica: STOP Vulkan %s (%d)\n", #call, result);                  \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)
typedef struct {
  VkImage image;
  VkImageView view;
  VkDeviceMemory memory;
#ifdef __ANDROID__
  struct AHardwareBuffer *panel;
#endif
} Image;

#include "dmabuf.h"

#ifdef PLUS_VULKAN
static VkPipelineCache play_cache;
#else
#define play_cache VK_NULL_HANDLE
#endif

static Image make_image(VkDevice device,
                        const VkPhysicalDeviceMemoryProperties *mem, uint32_t w,
                        uint32_t h, VkImageUsageFlags usage, unsigned levels,
                        VkFormat format, int shared) {
  Image im = {0};
  VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                          .imageType = VK_IMAGE_TYPE_2D,
                          .format = format,
                          .extent = {w, h, 1},
                          .mipLevels = levels,
                          .arrayLayers = 1,
                          .samples = VK_SAMPLE_COUNT_1_BIT,
                          .usage = usage};
#ifdef __ANDROID__
  VkExternalMemoryImageCreateInfo external = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = DMA_HANDLE};
  if (shared) ci.pNext = &external;
#else
  VkImageDrmFormatModifierListCreateInfoEXT modifiers = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
      .drmFormatModifierCount = 1,
      .pDrmFormatModifiers = &linear_modifier};
  VkExternalMemoryImageCreateInfo external = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .pNext = &modifiers,
      .handleTypes = DMA_HANDLE};
  if (shared) {
    ci.pNext = &external;
    ci.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
  }
#endif
  CHECK(vkCreateImage(device, &ci, NULL, &im.image));
#ifdef __ANDROID__
  if (shared) {
    // AHardwareBuffer images have no memory requirements query before binding.
    import_panel(device, &im, w, h);
  } else
#endif
  {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, im.image, &req);
    unsigned i = 0;
    while (i < mem->memoryTypeCount && (!(req.memoryTypeBits & (1u << i)) ||
                                        !(mem->memoryTypes[i].propertyFlags &
                                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
      ++i;
    REQUIRE(i < mem->memoryTypeCount);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                               .allocationSize = req.size,
                               .memoryTypeIndex = i};
#ifndef __ANDROID__
    VkMemoryDedicatedAllocateInfo dedicated = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .image = im.image};
    VkExportMemoryAllocateInfo export = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
        .pNext = &dedicated,
        .handleTypes = DMA_HANDLE};
    if (shared)
      ai.pNext = &export;
#endif
    CHECK(vkAllocateMemory(device, &ai, NULL, &im.memory));
  }
  CHECK(vkBindImageMemory(device, im.image, im.memory, 0));
  VkImageViewCreateInfo vc = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = im.image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = ci.format,
      .subresourceRange = {
          format == VK_FORMAT_D24_UNORM_S8_UINT
              ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
              : VK_IMAGE_ASPECT_COLOR_BIT,
          0, levels, 0, 1}};
  CHECK(vkCreateImageView(device, &vc, NULL, &im.view));
  return im;
}
static void release_image(VkDevice device, Image im) {
  vkDestroyImageView(device, im.view, NULL);
  vkDestroyImage(device, im.image, NULL);
  vkFreeMemory(device, im.memory, NULL);
#ifdef __ANDROID__
  if (im.panel) AHardwareBuffer_release(im.panel);
#endif
}

static VkBlendFactor factor(int x) {
  switch (x) {
  case 0:
    return VK_BLEND_FACTOR_ZERO;
  case 1:
    return VK_BLEND_FACTOR_ONE;
  case 768: return VK_BLEND_FACTOR_SRC_COLOR;
  case 769: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
  case 772: return VK_BLEND_FACTOR_DST_ALPHA;
  case 773: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
  case 774: return VK_BLEND_FACTOR_DST_COLOR;
  case 775: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
  case 32769: return VK_BLEND_FACTOR_CONSTANT_COLOR;
  case 32770: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
  case 32771: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
  case 32772: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
  case 770:
    return VK_BLEND_FACTOR_SRC_ALPHA;
  case 771:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  default:
    TEST(0);
  }
}
static VkBlendOp blend_op(int op) {
  switch (op) {
  case 32774: return VK_BLEND_OP_ADD;
  case 32778: return VK_BLEND_OP_SUBTRACT;
  case 32779: return VK_BLEND_OP_REVERSE_SUBTRACT;
  case 32775: return VK_BLEND_OP_MIN;
  case 32776: return VK_BLEND_OP_MAX;
  default: TEST(0);
  }
}
static VkSamplerAddressMode wrap(int x) {
  switch (x) {
  case 10497:
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
  case 33648:
    return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
  case 33071:
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  default:
    TEST(0);
  }
}
static void upload_texture(VkDevice device, const VkPhysicalDeviceMemoryProperties *mem,
                         VkCommandBuffer command, VkBuffer buf, Texture t,
                         Image *src, VkDescriptorImageInfo *images, int i) {
  TEST((t.mag == 9728 || t.mag == 9729) &&
       t.min >= 9984 && t.min <= 9987);
  VkSamplerCreateInfo si = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      // GL minification modes 9984..9987 encode the texel filter
      // in bit zero and the mip filter in bit one.
      .minFilter = (t.min & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
      .magFilter = t.mag == 9729 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
      .mipmapMode = (t.min & 2) ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                : VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .minLod = t.lo,
      .maxLod = t.hi,
      .addressModeU = wrap(t.s),
      .addressModeV = wrap(t.t)};
  CHECK(vkCreateSampler(device, &si, NULL, &images[i].sampler));
  src[i] =
      make_image(device, mem, t.w, t.h,
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                 t.hi + 1, VK_FORMAT_R8G8B8A8_UNORM, 0);
  images[i].imageView = src[i].view;
  images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkImageMemoryBarrier barrier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = src[i].image,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, t.hi + 1, 0, 1}};
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                       &barrier);
  for (int j = 0; j <= t.hi; j++) {
    int w = t.w >> j, h = t.h >> j;
    VkBufferImageCopy copy = {
        .bufferOffset = t.offset,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, j, 0, 1},
        .imageExtent = {w, h, 1}};
    vkCmdCopyBufferToImage(command, buf, src[i].image, barrier.newLayout, 1,
                           &copy);
    t.offset += w * h * 4;
  }
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  barrier.oldLayout = barrier.newLayout;
  barrier.newLayout = images[i].imageLayout;
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                       NULL, 1, &barrier);
}

static void bind_material(VkDevice device, VkDescriptorPool pool, VkDescriptorSetLayout layout,
                        VkBuffer buf, const Draw *d, const VkDescriptorImageInfo *images,
                        VkDescriptorSet *sets, int i, int instanced, int sequence) {
  VkDescriptorSetAllocateInfo sa = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &layout};
  CHECK(vkAllocateDescriptorSets(device, &sa, &sets[i]));
  VkDescriptorBufferInfo uniform = {buf, d->uniform,
                                    instanced ? Batch * Block : Block};
  VkWriteDescriptorSet writes[4];
  for (int k = 0; k < 4; k++) {
    writes[k] = (VkWriteDescriptorSet){
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = sets[i],
        .dstBinding = k,
        .descriptorCount = 1,
        .descriptorType = k < 3 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                            : sequence ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                                       : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    if (k == 3)
      writes[k].pBufferInfo = &uniform;
    // Inactive sampler bindings are never accessed by the shader.
    else
      writes[k].pImageInfo = &images[d->tex[k] < 0 ? 0 : d->tex[k]];
  }
  vkUpdateDescriptorSets(device, 4, writes, 0, NULL);
}

static const VkFormat packed_formats[8] = {
    VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R8G8B8A8_SSCALED,
    VK_FORMAT_R8G8B8A8_USCALED, VK_FORMAT_R16G16_SSCALED,
    VK_FORMAT_R8G8B8A8_USCALED, VK_FORMAT_R8G8B8A8_USCALED,
    VK_FORMAT_R8G8B8A8_USCALED, VK_FORMAT_R8G8B8A8_USCALED};

static int dual;
#ifdef BOSS_REPLAY
static int direct_panel, panel_slot[2];
#endif
#ifdef BOSS_GAME
enum { panel_export = 1 };
#else
enum { panel_export = 0 };
#endif
static VkPipeline make_pipeline(VkDevice device,
                                VkPipelineLayout pipeline_layout,
                                VkRenderPass pass, State s, int instanced,
                                uint32_t packed_stride) {
  TEST(s.mode == 4 || s.mode == 5);
  TEST(s.depth >= 512 && s.depth <= 519);
  VkVertexInputBindingDescription vb = {
      0, packed_stride ? packed_stride : Stride, VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription va[8];
  for (int i = 0; i < 8; i++)
    va[i] = (VkVertexInputAttributeDescription){
        i, 0, packed_stride ? packed_formats[i] : VK_FORMAT_R32G32B32A32_SFLOAT,
        packed_stride ? packed_offset[i] : i * 16};
  VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = s.program != 0,
      .depthWriteEnable = s.write,
      .depthCompareOp = s.depth - 512};
  VkPipelineShaderStageCreateInfo stages[2] = {0};
  for (int i = 0; i < 2; i++) {
    size_t len;
    const char *suffix = instanced ? (i ? "frag.inst.spv" : "vert.inst.spv")
                                   : (i ? "frag.spv" : "vert.spv");
    void *file = NULL;
    const void *code;
#ifdef PLUS_VULKAN
    if (s.program)
      code = play_spirv(s.program, i, &len);
    else
#endif
      code = file = source(s.program, suffix, &len);
    VkShaderModuleCreateInfo sc = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = len,
        .pCode = code};
    stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[i].pName = "main";
    stages[i].stage =
        i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    PLAY_START(module);
    CHECK(vkCreateShaderModule(device, &sc, NULL, &stages[i].module));
    PLAY_END(ModuleCost, module);
    free(file);
  }
  VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
      .vertexBindingDescriptionCount = 1,
      .pVertexBindingDescriptions = &vb,
      .vertexAttributeDescriptionCount = 8,
      .pVertexAttributeDescriptions = va};
  if (!s.program)
    vi.vertexBindingDescriptionCount = vi.vertexAttributeDescriptionCount = 0;
  VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = s.mode == 4 ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
                              : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
  VkViewport viewport = {0, 0, Width, Height, 0, 1};
  VkRect2D rect = {{0, 0}, {Width, Height}};
  VkPipelineViewportStateCreateInfo vs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &viewport,
      .scissorCount = 1,
      .pScissors = &rect};
  VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .frontFace = VK_FRONT_FACE_CLOCKWISE,
      .cullMode = s.cull == 2 ? VK_CULL_MODE_FRONT_BIT : s.cull ? VK_CULL_MODE_BACK_BIT : 0,
      .lineWidth = 1};
  VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState blend = {
      .colorWriteMask = s.mask,
      .blendEnable = s.blend,
      .colorBlendOp = blend_op(s.eq),
      .alphaBlendOp = blend_op(s.ae),
      .srcColorBlendFactor = factor(s.sr),
      .dstColorBlendFactor = factor(s.dr),
      .srcAlphaBlendFactor = factor(s.sa),
      .dstAlphaBlendFactor = factor(s.da)};
  VkPipelineColorBlendStateCreateInfo bs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &blend};
  VkDynamicState dynamic_states[] = {
      VK_DYNAMIC_STATE_VIEWPORT,
#ifdef PLUS_VULKAN
      VK_DYNAMIC_STATE_BLEND_CONSTANTS,
#endif
  };
  VkPipelineDynamicStateCreateInfo dynamic = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = sizeof dynamic_states / sizeof *dynamic_states,
      .pDynamicStates = dynamic_states};
  VkGraphicsPipelineCreateInfo ci = {
      .pDynamicState = dual ? &dynamic : NULL,
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vs,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pColorBlendState = &bs,
      .pDepthStencilState = &ds,
      .layout = pipeline_layout,
      .renderPass = pass};
  VkPipeline pipeline;
  PLAY_START(tPipelineCost);
  CHECK(vkCreateGraphicsPipelines(device, play_cache, 1, &ci, NULL,
                                  &pipeline));
  PLAY_END(PipelineCost, tPipelineCost);

  for (int i = 0; i < 2; i++)
    vkDestroyShaderModule(device, stages[i].module, NULL);
  return pipeline;
}
// These captured shaders consume attributes only, never gl_VertexIndex.
// Preserve strip order and duplicates. The linear control uses exactly the
// expanded stream but still goes through vkCmdDrawIndexed.
static void expand(uint8_t *mapped, const VkDeviceSize *offsets, int linear) {
  for (int i = 0; i < scene.draws; ++i) {
    const Draw *d = &scene.d[i];
    const uint16_t *indices = (const uint16_t *)(data + d->index);
    for (int j = 0; j < d->count; ++j) {
      memcpy(mapped + offsets[i] + j * Stride,
             data + d->vertex + indices[j] * Stride, Stride);
      if (linear)
        ((uint16_t *)(mapped + d->index))[j] = (uint16_t)j;
    }
  }
}

typedef struct {
  ReplayBuffers out;
  VkDevice device;
  VkQueue queue;
  VkFence fence;
  VkBuffer buffer;
  VkCommandBuffer *cmd;
  VkRenderPassBeginInfo *render;
  VkPipelineLayout layout;
  VkPipeline *pipelines, *batches;
  VkDescriptorSet *sets;
  void *pixels;
  VkDeviceMemory cached;
  VkImage shared;
  uint32_t family;
  int released;
} DrawContext;

#ifdef BOSS_REPLAY
#include "dual.h"
#endif

static int draw_range(DrawContext *ctx, VkCommandBuffer c, int first, int end,
                      int sequence, int instanced, int indexed) {
  VkBuffer buf = ctx->buffer;
  int calls = 0;
  vkCmdBindIndexBuffer(c, buf, 0, VK_INDEX_TYPE_UINT16);
  VkPipeline bound = VK_NULL_HANDLE;
  for (int i = first; i < end;) {
    Draw *d = &scene.d[i];
    VkDeviceSize offset = ctx->out.offsets[i];
    int slot = sequence ? seq.slot[i] : i;
#ifdef PLUS_VULKAN
    instanced = 0;
    if (i == first || memcmp(scene.blend[i], scene.blend[i - 1], sizeof scene.blend[i]))
      vkCmdSetBlendConstants(c, scene.blend[i]);
    const int32_t *vp = scene.viewport[i];
    if (i == first || memcmp(vp, scene.viewport[i - 1], sizeof scene.viewport[i])) {
      VkViewport viewport = {vp[0], vp[1], vp[2], vp[3], 0, 1};
      vkCmdSetViewport(c, 0, 1, &viewport);
    }
#endif
    int n = instanced ? instances(i, ctx->out.offsets) : 1;
    // Instancing requires the same cache offset, hence the same layout.
    int key = slot + (ctx->out.packed[i] ? MaxDraws : 0);
    VkPipeline pipeline = n > 1 ? ctx->batches[key] : ctx->pipelines[key];
    if (bound != pipeline) {
      vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      bound = pipeline;
    }
    vkCmdBindVertexBuffers(c, 0, 1, &buf, &offset);
    uint32_t dynamic = d->uniform;
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, ctx->layout, 0,
                            1, &ctx->sets[slot], sequence ? 1 : 0, &dynamic);
#ifdef BOSS_REPLAY
    // A nonzero byte offset names a resident, rebased index list.
    indexed = d->index != 0;
#endif
    if (indexed)
      vkCmdDrawIndexed(c, d->count, n, d->index / 2, 0, 0);
    else
      vkCmdDraw(c, d->count, n, 0, 0);
    i += n;
    calls++;
  }
  return calls;
}

#ifdef BOSS_GAME
static int parts;
static int record_parts(DrawContext *ctx, VkCommandBuffer primary,
                        const VkRenderPassBeginInfo *render);
#endif

static int record(DrawContext *ctx, int sequence, int instanced, int indexed,
                  int first, int screen) {
  int calls = 0;
  VkCommandBuffer c = ctx->cmd[1];
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkResetCommandBuffer(c, 0));
  CHECK(vkBeginCommandBuffer(c, &begin));
  if (ctx->released)
    ownership(c, ctx->shared, ctx->family, 1);
  VkRenderPassBeginInfo render = *ctx->render;
#ifdef BOSS_REPLAY
  if (dual) {
    if (direct_panel) {
      int dst = panel_slot[screen];
      ownership(c, screens.output[screen][dst].image, ctx->family, 1);
      render.framebuffer = screens.fb[screen][dst];
    } else if (screen)
      render.framebuffer = screens.bottom_fb;
    render.renderArea.extent.height = screen ? BottomHeight : Height;
    VkViewport vp = {0, 0, Width, render.renderArea.extent.height, 0, 1};
    vkCmdSetViewport(c, 0, 1, &vp);
  }
#else
  (void)screen;
#endif
#ifdef BOSS_GAME
  if (parts && !screen) {
    TEST(!first && dual && instanced && sequence);
    vkCmdBeginRenderPass(c, &render,
                         VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    calls = record_parts(ctx, c, &render);
  } else
#endif
  {
    vkCmdBeginRenderPass(c, &render, VK_SUBPASS_CONTENTS_INLINE);
    calls =
        draw_range(ctx, c, first, scene.draws, sequence, instanced, indexed);
  }
  vkCmdEndRenderPass(c);
#ifdef BOSS_REPLAY
  if (direct_panel)
    ownership(c, screens.output[screen][panel_slot[screen]].image, ctx->family,
              0);
#endif
  if (ctx->shared) {
    ownership(c, ctx->shared, ctx->family, 0);
    ctx->released = 1;
  }
  CHECK(vkEndCommandBuffer(c));

  return calls;
}

#ifdef BOSS_REPLAY
// Only the return trip needs host-cached memory. Keep the write-heavy
// vertex and uniform banks in their original coherent allocation.
static VkBuffer cached_buffer(VkDevice device, const VkPhysicalDeviceMemoryProperties *mem,
                              VkDeviceMemory *memory, void **pixels) {
  VkBuffer buffer;
  VkBufferCreateInfo bc = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                           .size = Width * Height * 4,
                           .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
  CHECK(vkCreateBuffer(device, &bc, NULL, &buffer));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(device, buffer, &req);
  unsigned flags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  unsigned type;
  for (type = 0; type < mem->memoryTypeCount; ++type)
    if ((req.memoryTypeBits & (1u << type)) &&
        (mem->memoryTypes[type].propertyFlags & flags) == flags)
      break;
  if (type == mem->memoryTypeCount) {
    VK_LOG("pica: STOP Vulkan host-cached colour buffer unavailable\n");
    exit(1);
  }
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                             .allocationSize = req.size,
                             .memoryTypeIndex = type};
  CHECK(vkAllocateMemory(device, &ai, NULL, memory));
  CHECK(vkBindBufferMemory(device, buffer, *memory, 0));
  CHECK(vkMapMemory(device, *memory, 0, VK_WHOLE_SIZE, 0, pixels));
  printf("readback type %u flags 0x%x\n", type, mem->memoryTypes[type].propertyFlags);
  return buffer;
}

static DrawContext *live;
static VkSemaphore signal_top;
void wait_top(void) {
  PLAY_START(tFenceWait);
  CHECK(
      vkWaitForFences(live->device, 1, &live->fence, VK_TRUE, 30000000000ull));
  PLAY_END(FenceWait, tFenceWait);
}
void finish_top(void) {
  wait_top();
  CHECK(vkResetFences(live->device, 1, &live->fence));
}
static int submit(int i) {
  VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = 1,
                       .pCommandBuffers = &live->cmd[i]};
  if (i == 1 && signal_top) {
    info.signalSemaphoreCount = 1;
    info.pSignalSemaphores = &signal_top;
  }
  CHECK(vkQueueSubmit(live->queue, 1, &info, live->fence));
  if (!info.signalSemaphoreCount) {
    finish_top();
    return -1;
  }
  // Export consumes the binary semaphore payload. The Vulkan fence is
  // waited at frame end before the command buffer and mapped inputs are reused.
  VkSemaphoreGetFdInfoKHR get = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
      .semaphore = signal_top,
      .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
  PFN_vkGetSemaphoreFdKHR export_fd =
      (PFN_vkGetSemaphoreFdKHR)vkGetDeviceProcAddr(live->device,
                                                   "vkGetSemaphoreFdKHR");
  TEST(export_fd);
  int fd;
  CHECK(export_fd(live->device, &get, &fd));
  // A sync_file value of -1 already represents a completed signal.
  TEST(fd >= -1);
  return fd;
}

// Match all varying inputs to record(), including the ownership acquire.
// The session owns one immutable set of pipelines, descriptors, attachments
// and buffer handles. Instances depend only on adjacent slots and offsets.
// Bytes may change without changing the commands. In overlap mode the
// CPU writes a different bank until the last submission completes.
#ifdef PLUS_VULKAN
typedef uint32_t CommandDraw[14];
#else
typedef uint32_t CommandDraw[6];
#endif
typedef struct {
  CommandDraw draws[MaxDraws];
  int count, acquire, calls, dst;
  VkCommandBuffer buffer;
} Recording;
static Recording recordings[2][2];
static int keep_commands, recent[2];
#ifdef PLUS_VULKAN
#include "play-resources.h"
#endif

#ifdef BOSS_GAME
// A changed mesh address alone invalidates a whole primary. Give moving
// meshes a repeatable address in a small stream per uniform bank. Compare
// with the recording we could otherwise reuse. Keep instance groups intact.
enum { StreamBase = 2 * MaxDraws * Block + Arena, StreamBytes = 192 * 1024 };
static int anchor_mesh;
static void anchor_vertices(void) {
  const int bank = scene.frame & 1;
  const Recording *old = &recordings[0][1 - recent[0]];
  ReplayBuffers *out = &live->out;
  const uint32_t base = StreamBase + bank * StreamBytes;
  uint32_t cursor = 0;
  TEST(keep_commands == 2 && scene.d[0].uniform == bank * MaxDraws * Block);
  for (int j = 0; j < scene.draws;) {
    int n = instances(j, out->offsets);
    const Draw *d = &scene.d[j];
    uint32_t bytes = d->count * Stride;
    if (j < old->count && !d->index && !out->packed[j] &&
        old->draws[j][0] != out->offsets[j] &&
        old->draws[j][1] == (uint32_t)seq.slot[j] &&
        old->draws[j][2] == out->packed[j] &&
        old->draws[j][3] == (uint32_t)d->count &&
        bytes <= StreamBytes - cursor) {
      TEST(out->offsets[j] >= 2 * MaxDraws * Block &&
           out->offsets[j] + bytes <= StreamBase);
      const uint8_t *src =
          out->shadow ? out->shadow + (out->offsets[j] - 2 * MaxDraws * Block)
                      : out->mapped + out->offsets[j];
      memcpy(out->mapped + base + cursor, src, bytes);
      for (int k = 0; k < n; ++k)
        out->offsets[j + k] = base + cursor;
      cursor += bytes;
    }
    j += n;
  }
}

// Each primary owns its secondaries. Reset only after its fence has
// retired and the primary has been reset. Never split an instance group.
enum { PartLength = 24, MaxParts = (MaxDraws + PartLength - 1) / PartLength };
typedef struct {
  VkCommandBuffer commands[MaxParts];
  CommandDraw keys[MaxDraws];
  int first[MaxParts], end[MaxParts], calls[MaxParts];
} Bank;
static Bank banks[2];
static unsigned parts_hit, parts_total;
static int record_parts(DrawContext *ctx, VkCommandBuffer primary,
                        const VkRenderPassBeginInfo *render) {
  int bank = recent[0];
  Bank *b = &banks[bank];
  Recording *r = &recordings[0][bank];
  TEST(primary == r->buffer && r->count == scene.draws);
  VkCommandBufferInheritanceInfo inherit = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO,
      .renderPass = render->renderPass};
  VkCommandBufferBeginInfo start = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT,
      .pInheritanceInfo = &inherit};
  int calls = 0, n = 0;
  for (int first = 0; first < scene.draws; ++n) {
    TEST(n < MaxParts);
    int end = first;
    while (end < scene.draws && end < first + PartLength)
      end += instances(end, ctx->out.offsets);
    size_t bytes = (end - first) * sizeof(CommandDraw);
    ++parts_total;
    if (b->first[n] == first && b->end[n] == end &&
        !memcmp(b->keys + first, r->draws + first, bytes)) {
      ++parts_hit;
    } else {
      VkCommandBuffer c = b->commands[n];
      CHECK(vkResetCommandBuffer(c, 0));
      CHECK(vkBeginCommandBuffer(c, &start));
      VkViewport vp = {0, 0, Width, Height, 0, 1};
      vkCmdSetViewport(c, 0, 1, &vp);
      b->calls[n] = draw_range(ctx, c, first, end, 1, 1, 0);
      CHECK(vkEndCommandBuffer(c));
      b->first[n] = first;
      b->end[n] = end;
    }
    calls += b->calls[n];
    first = end;
  }
  // Old tail ranges may overlap a new partition. Invalidate those
  // entries before replacing the one contiguous key snapshot.
  for (int i = n; i < MaxParts; ++i)
    b->end[i] = 0;
  memcpy(b->keys, r->draws, scene.draws * sizeof(CommandDraw));
  vkCmdExecuteCommands(primary, n, b->commands);
  return calls;
}
#endif

static int replay_commands(ReplayTimes *times, int first, int screen) {
  const int count = scene.draws - first;
  TEST(count > 0);
  if (!keep_commands)
    return record(live, 1, 1, 0, first, screen);
#ifdef BOSS_GAME
  if (anchor_mesh && !screen) {
    TEST(!first);
    anchor_vertices();
  }
#endif
  CommandDraw next[MaxDraws];
  for (int i = first; i < scene.draws; ++i) {
    Draw *d = &scene.d[i];
    TEST(live->out.offsets[i] <= UINT32_MAX);
    next[i][0] = (uint32_t)live->out.offsets[i];
    next[i][1] = seq.slot[i];
    next[i][2] = live->out.packed[i];
    next[i][3] = d->count;
    next[i][4] = d->index;
    next[i][5] = d->uniform;
#ifdef PLUS_VULKAN
    memcpy(next[i] + 10, scene.blend[i], sizeof scene.blend[i]);
    memcpy(next[i] + 6, scene.viewport[i], sizeof scene.viewport[i]);
#endif
  }
  size_t bytes = count * sizeof *next;
  for (int i = 0; i < keep_commands; ++i) {
    Recording *r = &recordings[screen][i];
    if (r->count == count && r->acquire == live->released &&
        (!direct_panel || r->dst == panel_slot[screen]) &&
        !memcmp(r->draws, next + first, bytes)) {
      recent[screen] = i;
      live->cmd[1] = r->buffer;
      times->reused = 1;
      return r->calls;
    }
  }
  recent[screen] = keep_commands == 2 ? 1 - recent[screen] : 0;
#ifdef BOSS_GAME
  if (!screen && getenv("PASS_TIMES")) {
    Recording *old = &recordings[0][recent[0]];
    int changed[6] = {};
    for (int j = 0; j < count && j < old->count; ++j)
      for (int k = 0; k < 6; ++k)
        changed[k] += old->draws[j][k] != next[j + first][k];
    fprintf(stderr, "KEYS %d %d %d %d %d %d %d %d %d\n", scene.frame, count,
            count - old->count, old->dst != panel_slot[0], changed[0],
            changed[1], changed[2], changed[3], changed[5]);
  }
#endif
  Recording *r = &recordings[screen][recent[screen]];
  live->cmd[1] = r->buffer;
  r->count = count;
  r->dst = panel_slot[screen];
  r->acquire = live->released;
  memcpy(r->draws, next + first, bytes);
  r->calls = record(live, 1, 1, 0, first, screen);
  return r->calls;
}

#ifdef BOSS_GAME
void export_screen(int i, int slot, ReplayBuffers *out) {
  export_color(live->device, screens.output[i][slot], out);
}
#endif

void record_screen(int screen, int slot, int first, ReplayTimes *times) {
  TEST(slot >= 0 && slot < panel_images(screen));
#ifdef PLUS_VULKAN
  flush_uploads();
  prepare_pipelines(first);
#endif
  panel_slot[screen] = slot;
  double start = now();
  TEST(dual && !screens.recorded[screen]);
  times->calls = replay_commands(times, first, screen);
  screens.recorded[screen] = live->cmd[1];
  times->render = now() - start;
}

// On a two-screen frame, submit the first completed pass while decoding
// the second. Uniform ranges are disjoint, and live geometry cannot be
// recycled in the same frame. The final fence covers both queue submissions.
static int sent = -1;
void submit_first(int screen, int slot) {
  TEST(sent < 0 && slot == panel_slot[screen] && screens.recorded[screen]);
  VkCommandBuffer list[] = {screens.recorded[screen], VK_NULL_HANDLE};
  if (!direct_panel)
    list[1] = live->cmd[6 + screen * 2 + slot];
  VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = direct_panel ? 1u : 2u,
                       .pCommandBuffers = list};
  CHECK(vkQueueSubmit(live->queue, 1, &info, VK_NULL_HANDLE));
  sent = screen;
}

void submit_screens(int dst[2], int shown[2], const uint8_t *initial[2]) {
  VkCommandBuffer list[5];
  unsigned n = 0;
  for (int i = 0; i < 2; ++i) {
    TEST(!!screens.recorded[i] == (dst[i] >= 0));
    if (screens.recorded[i] && i != sent) {
      list[n++] = screens.recorded[i];
      TEST(dst[i] == panel_slot[i]);
      if (!direct_panel)
        list[n++] = live->cmd[6 + i * 2 + dst[i]];
    }
  }
  if (initial[0] || initial[1]) {
    initial_screen(live, shown, initial, 0);
    list[n++] = live->cmd[0];
  }
  VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = n,
                       .pCommandBuffers = list};
  CHECK(vkQueueSubmit(live->queue, 1, &info, live->fence));
  screens.recorded[0] = screens.recorded[1] = VK_NULL_HANDLE;
  sent = -1;
}

#ifdef PLUS_VULKAN
void restore_panel(int screen, int slot, const uint8_t *rgba) {
  const uint8_t *pixels[2] = {NULL, NULL};
  int slots[2] = {slot, slot};
  pixels[screen] = rgba;
  initial_screen(live, slots, pixels, 1);
  submit(0); // Wait before reusing the staging area for another slot.
}
#endif

// Only verification reads the two completed Vulkan output images. Return
// each to its sampling layout so a held screen can be inspected again.
const uint8_t *read_screen(int i, int slot) {
  VkCommandBuffer c = live->cmd[2];
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkResetCommandBuffer(c, 0));
  CHECK(vkBeginCommandBuffer(c, &begin));
  Image im = screens.output[i][slot];
  transition(c, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
  VkBufferImageCopy copy = {
      .bufferOffset = screens.scratch,
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {Width, i ? BottomHeight : Height, 1}};
  vkCmdCopyImageToBuffer(c, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         live->buffer, 1, &copy);
  transition(c, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
  VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                          .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0,
                       NULL);
  CHECK(vkEndCommandBuffer(c));
  submit(2);
  return live->pixels;
}

const void *render_top(ReplayTimes *times) {
  double start = now();
  times->calls = replay_commands(times, 0, 0);
  times->sync_fd = submit(1);
  double done = now();
  if (live->shared) {
    times->render = done - start;
    return NULL;
  }
  submit(2);
  if (live->cached) {
    // The transfer is complete and visible to the host. Discard stale CPU
    // lines before reading this non-coherent mapping. It has no host writes.
    VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                 .memory = live->cached,
                                 .size = VK_WHOLE_SIZE};
    CHECK(vkInvalidateMappedMemoryRanges(live->device, 1, &range));
  }
  times->render = done - start;
  times->copy = now() - done;
  return live->pixels;
}

int run_native(void) {
  int sequence = 1, stream = 0, indexed = 0, linear = 0, instanced = 1;
  dual = play_option("DUAL_SCREEN") != NULL;
#ifdef BOSS_GAME
  direct_panel = play_option("DIRECT_PANEL") != NULL;
  TEST(!direct_panel || dual);
  TEST(!getenv("LOWER_CACHE") || direct_panel);
  fprintf(stderr, "DIRECT_PANEL %d\n", direct_panel);
#endif
#ifdef PLUS_VULKAN
  TEST(dual && direct_panel && !getenv("LOWER_CACHE") && !getenv("PARTS"));
  memset(&scene, 0, sizeof scene);
  memset(&seq, 0, sizeof seq);
  memset(&screens, 0, sizeof screens);
  memset(recordings, 0, sizeof recordings);
  sent = -1;
  data = NULL;
  instanced = 0;
#else
  load_assets();
#endif
#else
int main(int argc, char **argv) {
  TEST(argc == 2 || argc == 3);
  const char *mode = argc == 3 ? argv[2] : "vk";
  int linear = !strcmp(mode, "linear"), stream = !strcmp(mode, "stream");
  int indexed = linear || !strcmp(mode, "vk");
  int sequence = !strcmp(argv[1], "sequence");
  int instanced = !strcmp(mode, "vk-inst");
  int reuse = instanced || !strcmp(mode, "cache");
  if (sequence) {
    TEST(reuse || stream);
    load_sequence();
  } else {
    TEST(indexed || stream || !strcmp(mode, "expanded"));
    load_scene(2, argv);
  }
#endif
  int materials = scene.draws;
  VkDeviceSize offsets[MaxDraws];
  uint32_t output_offset = scene.bytes;
  if (sequence) {
    output_offset = MaxDraws * Block + Arena;
#ifdef BOSS_GAME
    // Keep a second uniform bank ahead of the geometry arena.
    output_offset += MaxDraws * Block;
    anchor_mesh = getenv("ANCHOR_MESH") != NULL;
    if (anchor_mesh) {
      TEST(play_option("OVERLAP") && play_option("DEFER_IDLE"));
      output_offset += 2 * StreamBytes;
    }
    fprintf(stderr, "ANCHOR_MESH %d\n", anchor_mesh);
#endif
    TEST(scene.bytes <= (int)output_offset);
  } else
    for (int i = 0; i < scene.draws; ++i) {
      offsets[i] = scene.d[i].vertex;
      if (linear || !indexed) {
        offsets[i] = output_offset;
        output_offset += scene.d[i].count * Stride;
        TEST(output_offset <= 64 * 1024 * 1024);
      }
    }
  uint32_t bytes = output_offset + Width * Height * 4 * (dual ? 2 : 1);
#ifdef PLUS_VULKAN
  bytes += UploadBytes;
#endif
  int shared = 0;
#ifdef BOSS_REPLAY
  shared = getenv("DMA_RGBA") != NULL;
  TEST(!dual || (!shared && !getenv("CACHED_RGBA") && !getenv("STAGE_RGBA")));
  TEST(!shared || (!getenv("CACHED_RGBA") && !getenv("STAGE_RGBA")));
#endif
  VkInstance instance;
  VkInstanceCreateInfo ic = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  if (shared || panel_export) {
    ic.enabledExtensionCount =
        sizeof dma_instance_extensions / sizeof *dma_instance_extensions;
    ic.ppEnabledExtensionNames = dma_instance_extensions;
  }
  CHECK(vkCreateInstance(&ic, NULL, &instance));
  uint32_t n = 0;
  CHECK(vkEnumeratePhysicalDevices(instance, &n, NULL));
  REQUIRE(n == 1);
  VkPhysicalDevice gpu;
  CHECK(vkEnumeratePhysicalDevices(instance, &n, &gpu));
  VkPhysicalDeviceProperties props;
  VkFormatProperties depth_props;
  vkGetPhysicalDeviceFormatProperties(gpu, VK_FORMAT_D24_UNORM_S8_UINT,
                                      &depth_props);
  TEST(depth_props.optimalTilingFeatures &
       VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
  vkGetPhysicalDeviceProperties(gpu, &props);
  TEST(!instanced || props.limits.maxUniformBufferRange >= Batch * Block);
#ifdef __ANDROID__
  VK_LOG("Vulkan: %s, %dx\n", props.deviceName, PanelScale);
#else
  printf("boss: %s\n", props.deviceName);
#endif
  fflush(stdout);
  REQUIRE(props.limits.minUniformBufferOffsetAlignment <= 256);
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, NULL);
  VkQueueFamilyProperties families[n];
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families);
  uint32_t family = 0;
  while (family < n && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
    ++family;
  REQUIRE(family < n);
  float priority = 1;
  VkDeviceQueueCreateInfo qc = {.sType =
                                    VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                .queueFamilyIndex = family,
                                .queueCount = 1,
                                .pQueuePriorities = &priority};
  VkDeviceCreateInfo dc = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                           .queueCreateInfoCount = 1,
                           .pQueueCreateInfos = &qc};
  VkDevice device;
  VkImageUsageFlags color_usage =
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if (dual)
    color_usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
  if (shared || panel_export) {
    dc.enabledExtensionCount =
        sizeof dma_device_extensions / sizeof *dma_device_extensions;
    dc.ppEnabledExtensionNames = dma_device_extensions;
    check_export(instance, gpu,
                 panel_export ? (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                 VK_IMAGE_USAGE_SAMPLED_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT)
                              : color_usage);
  }
  CHECK(vkCreateDevice(gpu, &dc, NULL, &device));
  VkQueue queue;
  vkGetDeviceQueue(device, family, 0, &queue);
  VkBuffer buf;
  VkBufferCreateInfo bc = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                           .size = bytes,
                           .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                    VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                                    VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                    VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT};
  CHECK(vkCreateBuffer(device, &bc, NULL, &buf));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(device, buf, &req);
  VkPhysicalDeviceMemoryProperties mem;
  vkGetPhysicalDeviceMemoryProperties(gpu, &mem);
  unsigned flags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  unsigned type = 0;
  while (type < mem.memoryTypeCount &&
         (!(req.memoryTypeBits & (1u << type)) ||
          (mem.memoryTypes[type].propertyFlags & flags) != flags))
    ++type;
  REQUIRE(type < mem.memoryTypeCount);
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                             .allocationSize = req.size,
                             .memoryTypeIndex = type};
  VkDeviceMemory allocation;
  CHECK(vkAllocateMemory(device, &ai, NULL, &allocation));
  CHECK(vkBindBufferMemory(device, buf, allocation, 0));
  void *mapped;
  CHECK(vkMapMemory(device, allocation, 0, bytes, 0, &mapped));
  if (scene.bytes) memcpy(mapped, data, scene.bytes);
  if (!sequence && !stream && (linear || !indexed))
    expand(mapped, offsets, linear);
  if (!sequence && !stream)
    free(data);
  VkCommandPoolCreateInfo cp = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = family};
  VkCommandPool commands;
  CHECK(vkCreateCommandPool(device, &cp, NULL, &commands));
  unsigned command_count = 3;
#ifdef BOSS_REPLAY
  keep_commands = play_option("KEEP_COMMANDS") != NULL;
  if (play_option("SECOND_COMMAND")) {
    TEST(keep_commands);
    keep_commands = 2;
    command_count++;
  }
#endif
  VkCommandBufferAllocateInfo ca = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = commands,
      .commandBufferCount = command_count};
  if (dual) {
    TEST(command_count == 4);
    ca.commandBufferCount = 10;
  }
  VkCommandBuffer cmd[10];
  CHECK(vkAllocateCommandBuffers(device, &ca, cmd));
#ifdef BOSS_GAME
  parts = getenv("PARTS") != NULL;
  if (parts) {
    TEST(direct_panel && keep_commands == 2);
    ca.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    ca.commandBufferCount = MaxParts;
    for (int i = 0; i < 2; ++i)
      CHECK(vkAllocateCommandBuffers(device, &ca, banks[i].commands));
  }
#endif
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  for (int i = 0; i < 3; i += 2)
    CHECK(vkBeginCommandBuffer(cmd[i], &begin));
  VkAttachmentDescription attachment = {
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkAttachmentDescription attachments[2] = {attachment, attachment};
  attachments[1].format = VK_FORMAT_D24_UNORM_S8_UINT;
  attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  VkAttachmentReference depthRef = {1, attachments[1].finalLayout};
  VkSubpassDescription sub = {.pDepthStencilAttachment = &depthRef,
                              .colorAttachmentCount = 1,
                              .pColorAttachments = &ref};
  VkRenderPassCreateInfo rc = {.sType =
                                   VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                               .attachmentCount = 2,
                               .pAttachments = attachments,
                               .subpassCount = 1,
                               .pSubpasses = &sub};
  VkRenderPass pass;
  CHECK(vkCreateRenderPass(device, &rc, NULL, &pass));
  VkDescriptorSetLayoutBinding bindings[4];
  for (int i = 0; i < 3; i++)
    bindings[i] = (VkDescriptorSetLayoutBinding){
        i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
        VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
  bindings[3] = (VkDescriptorSetLayoutBinding){
      3,
      sequence ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
               : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
      1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
  VkDescriptorSetLayoutCreateInfo lc = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 4,
      .pBindings = bindings};
  VkDescriptorSetLayout layout;
  CHECK(vkCreateDescriptorSetLayout(device, &lc, NULL, &layout));
  int set_count = scene.draws + (dual ? 2 : 0);
#ifdef PLUS_VULKAN
  set_count += MaxDraws;
#endif
  VkDescriptorPoolSize sizes[] = {{bindings[0].descriptorType, 3 * set_count},
                                  {bindings[3].descriptorType, set_count}};
  VkDescriptorPoolCreateInfo pc = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = set_count,
      .poolSizeCount = 2,
      .pPoolSizes = sizes};
  VkDescriptorPool pool;
  CHECK(vkCreateDescriptorPool(device, &pc, NULL, &pool));
  VkPipelineLayoutCreateInfo pl = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &layout};
  VkPipelineLayout pipeline_layout;
  CHECK(vkCreatePipelineLayout(device, &pl, NULL, &pipeline_layout));
  Image src[MaxTextures];
  VkDescriptorImageInfo images[MaxTextures];
  for (int i = 0; i < scene.textures; i++) {
    Texture t = scene.t[i];
    upload_texture(device, &mem, cmd[0], buf, t, src, images, i);
  }
  uint32_t packed_stride = 0;
#ifdef BOSS_REPLAY
#ifdef __ANDROID__
  // expand() also handles meshes outside the packed layout.
  VkFormatProperties expanded;
  vkGetPhysicalDeviceFormatProperties(gpu, VK_FORMAT_R32G32B32A32_SFLOAT, &expanded);
  TEST(expanded.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT);
#endif
  if (play_option("PACK_VERTEX")) {
    packed_stride = getenv("PAD_VERTEX") ? Stride : PackedStride;
    for (unsigned i = 0; i < 8; ++i) {
      VkFormatProperties format;
      vkGetPhysicalDeviceFormatProperties(gpu, packed_formats[i], &format);
#ifdef __ANDROID__
      // The RG DDS Adreno lacks scaled byte and short vertex fetch.
      // A zero stride selects the same float conversion as other meshes.
      if (!(format.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)) {
        VK_LOG("Vulkan: expanding vertices to float (format %d unavailable)\n", packed_formats[i]);
        packed_stride = 0;
        break;
      }
#else
      TEST(format.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT);
#endif
    }
  }
#endif
  VkPipeline pipelines[2 * MaxDraws], batches[2 * MaxDraws];
  VkDescriptorSet sets[MaxDraws];
  int owner[MaxDraws];
  for (int i = 0; i < scene.draws; i++) {
    Draw *d = &scene.d[i];
    int j = 0;
    while (j < i && memcmp(&scene.d[j].state, &d->state, sizeof(State)))
      j++;
    owner[i] = j;
    for (int base = 0; base <= (packed_stride ? MaxDraws : 0);
         base += MaxDraws) {
      uint32_t stride = base ? packed_stride : 0;
      pipelines[base + i] = j < i ? pipelines[base + j]
                                  : make_pipeline(device, pipeline_layout, pass,
                                                  d->state, 0, stride);
      if (instanced)
        batches[base + i] = j < i ? batches[base + j]
                                  : make_pipeline(device, pipeline_layout, pass,
                                                  d->state, 1, stride);
    }
    bind_material(device, pool, layout, buf, d, images, sets, i, instanced, sequence);
  }
  Image color = make_image(device, &mem, Width, Height, color_usage, 1,
                           attachment.format, shared);
  Image depth = make_image(device, &mem, Width, Height,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 1,
                           attachments[1].format, 0);
  VkImageView views[] = {color.view, depth.view};
  VkFramebufferCreateInfo fc = {.sType =
                                    VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                .renderPass = pass,
                                .attachmentCount = 2,
                                .pAttachments = views,
                                .width = Width,
                                .height = Height,
                                .layers = 1};
  VkFramebuffer fb;
  CHECK(vkCreateFramebuffer(device, &fc, NULL, &fb));
  VkClearValue clear[2] = {0};
  clear[1].depthStencil.depth = 1;
  VkRenderPassBeginInfo render = {.sType =
                                      VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                  .renderPass = pass,
                                  .framebuffer = fb,
                                  .renderArea = {{0, 0}, {Width, Height}},
                                  .clearValueCount = 2,
                                  .pClearValues = clear};
  VkImageMemoryBarrier barrier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .oldLayout = attachment.finalLayout,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = color.image,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd[2], VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                       &barrier);
  VkBufferImageCopy output = {
      .bufferOffset = output_offset,
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {Width, Height, 1}};
  VkBuffer destination = buf;
  VkDeviceMemory cached = VK_NULL_HANDLE;
  void *pixels = (uint8_t *)mapped + output_offset;
#ifdef BOSS_REPLAY
  if (getenv("CACHED_RGBA")) {
    destination = cached_buffer(device, &mem, &cached, &pixels);
    output.bufferOffset = 0;
  }
#endif
  vkCmdCopyImageToBuffer(cmd[2], color.image, barrier.newLayout, destination, 1,
                         &output);
  VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                          .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd[2], VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0,
                       NULL);

  CHECK(vkEndCommandBuffer(cmd[2]));
  VkFenceCreateInfo fence_info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  CHECK(vkCreateFence(device, &fence_info, NULL, &fence));
  DrawContext draws = {{
                           seq.materials,
                           seq.states,
                           data,
                           mapped,
                           offsets,
                           seq.slot,
                           &scene,
                           Arena,
                           -1,
                           0,
                           0,
                           packed_stride,
                           {0},
#ifdef BOSS_GAME
                           NULL,
#endif
#ifdef __ANDROID__
                           NULL,
#endif
                       },
                       device,
                       queue,
                       fence,
                       buf,
                       cmd,
                       &render,
                       pipeline_layout,
                       pipelines,
                       batches,
                       sets,
                       pixels,
                       cached,
                       shared ? color.image : VK_NULL_HANDLE,
                       family,
                       0};
  if (shared)
    export_color(device, color, &draws.out);
#ifdef BOSS_REPLAY
#ifndef __ANDROID__
  if (getenv("DMA_SYNC")) {
    TEST(shared);
    signal_top = make_signal(instance, gpu, device);
  }
#endif
  recordings[0][0].buffer = cmd[1];
  if (keep_commands == 2)
    recordings[0][1].buffer = cmd[3];
  if (dual) {
    recordings[1][0].buffer = cmd[4];
    recordings[1][1].buffer = cmd[5];
    create_screens(&draws, &mem, color, fc, pool, layout, output_offset);
    for (int i = 0; i < 2; ++i)
      for (int j = 0; j < 2; ++j)
        if (!direct_panel)
          record_transfer(&draws, i, j);
  }
  live = &draws;
  CHECK(vkEndCommandBuffer(cmd[0]));
  submit(0);
#ifdef PLUS_VULKAN
#ifdef __ANDROID__
  CHECK(android_cache_open(device, &props, &play_cache));
#else
  if (getenv("VK_PLAY_PIPELINES")) {
    VkPipelineCacheCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    CHECK(vkCreatePipelineCache(device, &info, NULL, &play_cache));
  }
#endif
  resources = (Resources){.mem = &mem, .src = src, .images = images, .layout = layout,
                          .pool = pool, .staging = bytes - UploadBytes};
#endif
#ifdef PLAY_PREPARE
#ifdef __ANDROID__
  if (!play_option("VK_SKIP_PREPARE"))
#else
  if (!play_option("VK_SKIP_PREPARE") && live->out.packed_stride == PackedStride)
#endif
    prepare_boot();
#endif
#ifdef __ANDROID__
  if (!play_cancelled()) android_cache_save(device, play_cache);
#endif
  if (!play_cancelled()) replay_boss(&draws.out);
#ifdef PLUS_VULKAN
  store_shaders();
  end_resources();
  if (play_cache) {
    size_t bytes = 0;
    CHECK(vkGetPipelineCacheData(device, play_cache, &bytes, NULL));
    VK_LOG("Vulkan: pipeline cache size %zu bytes\n", bytes);
#ifdef __ANDROID__
    android_cache_save(device, play_cache);
#endif
    vkDestroyPipelineCache(device, play_cache, NULL);
    play_cache = VK_NULL_HANDLE;
  }
#endif
#ifdef BOSS_GAME
  fprintf(stderr, "PARTS %d hits %u of %u\n", parts, parts_hit, parts_total);
#endif
  if (dual)
    destroy_screens(device);
  live = NULL;
  if (signal_top)
    vkDestroySemaphore(device, signal_top, NULL);
#else
  CHECK(vkEndCommandBuffer(cmd[0]));
  double times[Samples];
  int finish = sequence ? seq.frames : Samples;
  for (int k = sequence ? -1 : -Warm - 1; k <= finish; k++) {
    int phase = k < (sequence ? 0 : -Warm) ? 0 : k == finish ? 2 : 1;
    if (sequence && phase == 2)
      break;
    Stats stats = {0};
    int calls = 0;
    if (sequence && phase == 1)
      next_frame(k);
    double upload = now();
    if (sequence && phase == 1)
      memcpy(mapped, data, scene.draws * Block);
    double prepared = 0;
    VkCommandBuffer c = cmd[phase];
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .commandBufferCount = 1,
                           .pCommandBuffers = &c};
    double start = now();
    if (phase == 1) {
      if (sequence) {
        stats = prepare_geometry((uint8_t *)mapped + MaxDraws * Block, offsets,
                                 reuse);
        prepared = now() - start;
      } else if (stream)
        expand(mapped, offsets, 0);
      calls = record(&draws, sequence, instanced, indexed, 0, 0);
    }
    CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, 30000000000ull));
    CHECK(vkResetFences(device, 1, &fence));
    if (sequence && phase == 1) {
      double end = now();
      printf("frame %s %d %d %.4f %.4f %.4f %d %d %d %d %d %d %d\n", mode,
             scene.frame, scene.draws, end - start, start - upload, prepared,
             stats.previous, stats.same, stats.rebuilt, stats.vertices,
             stats.resets, cache.output, calls);
      if (seq.verify) {
        submit.pCommandBuffers = &cmd[2];
        CHECK(vkQueueSubmit(queue, 1, &submit, fence));
        CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, 30000000000ull));
        CHECK(vkResetFences(device, 1, &fence));
        verify_frame(mode, (uint8_t *)mapped + output_offset);
      }
    } else if (!sequence && k >= 0 && k < Samples)
      times[k] = now() - start;
  }
  if (sequence)
    fclose(seq.file);
  else
    result(mode, times, (uint8_t *)mapped + output_offset);
#endif
  if (sequence || stream)
    free(data);
  vkDestroyFence(device, fence, NULL);
  vkDestroyCommandPool(device, commands, NULL);
  vkDestroyFramebuffer(device, fb, NULL);
  vkDestroyDescriptorPool(device, pool, NULL);
  for (int i = 0; i < materials; i++)
    if (i == owner[i]) {
      for (int base = 0; base <= (packed_stride ? MaxDraws : 0);
           base += MaxDraws) {
        vkDestroyPipeline(device, pipelines[base + i], NULL);
        if (instanced)
          vkDestroyPipeline(device, batches[base + i], NULL);
      }
    }
  for (int i = 0; i < scene.textures; i++) {
    vkDestroySampler(device, images[i].sampler, NULL);
    release_image(device, src[i]);
  }
  release_image(device, color);
  release_image(device, depth);
  vkDestroyRenderPass(device, pass, NULL);
  vkDestroyPipelineLayout(device, pipeline_layout, NULL);
  vkDestroyDescriptorSetLayout(device, layout, NULL);
  if (cached) {
    vkUnmapMemory(device, cached);
    vkDestroyBuffer(device, destination, NULL);
    vkFreeMemory(device, cached, NULL);
  }
  vkUnmapMemory(device, allocation);
  vkDestroyBuffer(device, buf, NULL);
  vkFreeMemory(device, allocation, NULL);
  vkDestroyDevice(device, NULL);
  vkDestroyInstance(instance, NULL);
  return 0;
}
