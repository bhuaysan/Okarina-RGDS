// Nearest sampling with the same two strips and RGBA8 targets as gles.cpp.
#include "fragment.h"
#include "vertex.h"
typedef struct {
  VkImage image;
  VkImageView view;
  VkDeviceMemory memory;
} Image;

static Image make_image(VkDevice device,
                        const VkPhysicalDeviceMemoryProperties *mem, uint32_t w,
                        uint32_t h, VkImageUsageFlags usage) {
  Image im;
  VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                          .imageType = VK_IMAGE_TYPE_2D,
                          .format = VK_FORMAT_R8G8B8A8_UNORM,
                          .extent = {w, h, 1},
                          .mipLevels = 1,
                          .arrayLayers = 1,
                          .samples = VK_SAMPLE_COUNT_1_BIT,
                          .usage = usage};
  CHECK(vkCreateImage(device, &ci, NULL, &im.image));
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
  CHECK(vkAllocateMemory(device, &ai, NULL, &im.memory));
  CHECK(vkBindImageMemory(device, im.image, im.memory, 0));
  VkImageViewCreateInfo vc = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = im.image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = ci.format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  CHECK(vkCreateImageView(device, &vc, NULL, &im.view));
  return im;
}
static void release_image(VkDevice device, Image im) {
  vkDestroyImageView(device, im.view, NULL);
  vkDestroyImage(device, im.image, NULL);
  vkFreeMemory(device, im.memory, NULL);
}

static void draw(VkDevice device, VkQueue queue, uint32_t family,
                 const VkPhysicalDeviceMemoryProperties *mem, VkBuffer buf,
                 uint32_t *pixels) {
  VkCommandPoolCreateInfo cp = {.sType =
                                    VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                .queueFamilyIndex = family};
  VkCommandPool commands;
  CHECK(vkCreateCommandPool(device, &cp, NULL, &commands));
  VkCommandBufferAllocateInfo ca = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = commands,
      .commandBufferCount = 3};
  VkCommandBuffer cmd[3];
  CHECK(vkAllocateCommandBuffers(device, &ca, cmd));
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  for (int i = 0; i < 3; i++)
    CHECK(vkBeginCommandBuffer(cmd[i], &begin));
  VkAttachmentDescription attachment = {
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {.colorAttachmentCount = 1,
                              .pColorAttachments = &ref};
  VkRenderPassCreateInfo rc = {.sType =
                                   VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                               .attachmentCount = 1,
                               .pAttachments = &attachment,
                               .subpassCount = 1,
                               .pSubpasses = &sub};
  VkRenderPass pass;
  CHECK(vkCreateRenderPass(device, &rc, NULL, &pass));
  VkDescriptorSetLayoutBinding binding = {
      0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
      VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
  VkDescriptorSetLayoutCreateInfo lc = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1,
      .pBindings = &binding};
  VkDescriptorSetLayout layout;
  CHECK(vkCreateDescriptorSetLayout(device, &lc, NULL, &layout));
  VkDescriptorPoolSize size = {binding.descriptorType, 2};
  VkDescriptorPoolCreateInfo pc = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 2,
      .poolSizeCount = 1,
      .pPoolSizes = &size};
  VkDescriptorPool pool;
  CHECK(vkCreateDescriptorPool(device, &pc, NULL, &pool));
  VkPipelineLayoutCreateInfo pl = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &layout};
  VkPipelineLayout pipeline_layout;
  CHECK(vkCreatePipelineLayout(device, &pl, NULL, &pipeline_layout));
  VkPipelineShaderStageCreateInfo stages[2] = {0};
  for (int i = 0; i < 2; i++) {
    VkShaderModuleCreateInfo sc = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = i ? sizeof(fragment) : sizeof(vertex),
        .pCode = i ? fragment : vertex};
    stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[i].pName = "main";
    stages[i].stage =
        i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    CHECK(vkCreateShaderModule(device, &sc, NULL, &stages[i].module));
  }
  VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
  VkViewport viewport = {0, 0, 1024, 768, 0, 1};
  VkRect2D rect = {{0, 0}, {1024, 768}};
  VkPipelineViewportStateCreateInfo vs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &viewport,
      .scissorCount = 1,
      .pScissors = &rect};
  VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .lineWidth = 1};
  VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState blend = {.colorWriteMask = 15};
  VkPipelineColorBlendStateCreateInfo bs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &blend};
  VkGraphicsPipelineCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vs,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pColorBlendState = &bs,
      .layout = pipeline_layout,
      .renderPass = pass};
  VkPipeline pipeline;
  CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &ci, NULL,
                                  &pipeline));
  VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                            .minFilter = VK_FILTER_NEAREST,
                            .magFilter = VK_FILTER_NEAREST};
  VkSampler sampler;
  CHECK(vkCreateSampler(device, &si, NULL, &sampler));
  Image src[2], dst[2];
  VkFramebuffer fb[2];
  for (int z = 0; z < 2; z++) {
    uint32_t rows = z ? 640 : 800;
    src[z] = make_image(device, mem, 480, rows,
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                            VK_IMAGE_USAGE_SAMPLED_BIT);
    dst[z] = make_image(device, mem, 1024, 768,
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = src[z].image,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd[0], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                         &barrier);
    VkBufferImageCopy copy = {
        .bufferOffset = z * 800 * 480 * 4,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {480, rows, 1}};
    vkCmdCopyBufferToImage(cmd[0], buf, src[z].image, barrier.newLayout, 1,
                           &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = barrier.newLayout;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(cmd[0], VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                         NULL, 1, &barrier);
    VkDescriptorSetAllocateInfo sa = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &layout};
    VkDescriptorSet set;
    CHECK(vkAllocateDescriptorSets(device, &sa, &set));
    VkDescriptorImageInfo image = {sampler, src[z].view, barrier.newLayout};
    VkWriteDescriptorSet write = {.sType =
                                      VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                  .dstSet = set,
                                  .descriptorCount = 1,
                                  .descriptorType = binding.descriptorType,
                                  .pImageInfo = &image};
    vkUpdateDescriptorSets(device, 1, &write, 0, NULL);
    VkFramebufferCreateInfo fc = {.sType =
                                      VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                  .renderPass = pass,
                                  .attachmentCount = 1,
                                  .pAttachments = &dst[z].view,
                                  .width = 1024,
                                  .height = 768,
                                  .layers = 1};
    CHECK(vkCreateFramebuffer(device, &fc, NULL, &fb[z]));
    VkRenderPassBeginInfo start = {.sType =
                                       VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                   .renderPass = pass,
                                   .framebuffer = fb[z],
                                   .renderArea = rect};
    vkCmdBeginRenderPass(cmd[1], &start, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd[1], VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd[1], VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_layout, 0, 1, &set, 0, NULL);
    vkCmdDraw(cmd[1], 4, 1, 0, 0);
    vkCmdEndRenderPass(cmd[1]);
    barrier.image = dst[z].image;
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = attachment.finalLayout;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(cmd[2], VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                         &barrier);
    copy.bufferOffset = 4 * (input + z * 1024 * 768);
    copy.imageExtent = (VkExtent3D){1024, 768, 1};
    vkCmdCopyImageToBuffer(cmd[2], dst[z].image, barrier.newLayout, buf, 1,
                           &copy);
  }
  VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                          .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd[2], VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0,
                       NULL);
  for (int i = 0; i < 3; i++)
    CHECK(vkEndCommandBuffer(cmd[i]));
  VkFenceCreateInfo fc = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  CHECK(vkCreateFence(device, &fc, NULL, &fence));
  double times[count];
  // Upload once, time the draws, then read back once.
  for (int i = -21; i <= count; i++) {
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .commandBufferCount = 1,
                           .pCommandBuffers = &cmd[i == -21     ? 0
                                                   : i == count ? 2
                                                                : 1]};
    double start = now();
    CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, 2000000000ull));
    CHECK(vkResetFences(device, 1, &fence));
    if (i >= 0 && i < count)
      times[i] = now() - start;
  }
  report(pixels, times);
  vkDestroyFence(device, fence, NULL);
  vkDestroyCommandPool(device, commands, NULL);
  vkDestroyDescriptorPool(device, pool, NULL);
  for (int i = 0; i < 2; i++) {
    vkDestroyFramebuffer(device, fb[i], NULL);
    release_image(device, src[i]);
    release_image(device, dst[i]);
    vkDestroyShaderModule(device, stages[i].module, NULL);
  }
  vkDestroySampler(device, sampler, NULL);
  vkDestroyPipeline(device, pipeline, NULL);
  vkDestroyRenderPass(device, pass, NULL);
  vkDestroyPipelineLayout(device, pipeline_layout, NULL);
  vkDestroyDescriptorSetLayout(device, layout, NULL);
}
