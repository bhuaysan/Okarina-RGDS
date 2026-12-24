#pragma once

// Two independent render targets and the RGB screens that survive until the
// next DisplayTransfer. Each screen alternates between two guest addresses.
// A guest address can point to a retained physical lower image.
#ifndef BOSS_GAME
enum { MaxPanelImages = 2 };
static int panel_images(int screen) {
  (void)screen;
  return 2;
}
#else
int panel_images(int screen) {
#ifdef PLUS_VULKAN
  (void)screen;
  return ScreenSlots;
#else
  return screen && getenv("LOWER_CACHE") ? MaxPanelImages : 2;
#endif
}
#endif
static struct {
  Image colour[2], bottom_depth, output[2][MaxPanelImages];
  VkFramebuffer bottom_fb, fb[2][MaxPanelImages];
  VkRenderPass pass;
  VkDescriptorSet set[2];
  VkSampler sampler;
  VkPipeline pipeline;
  VkCommandBuffer recorded[2];
  uint32_t scratch;
} screens;

static void create_screens(DrawContext *ctx,
                           const VkPhysicalDeviceMemoryProperties *mem,
                           Image upper, VkFramebufferCreateInfo fc,
                           VkDescriptorPool pool, VkDescriptorSetLayout layout,
                           uint32_t scratch) {
  VkDevice device = ctx->device;
  screens.scratch = scratch;
  screens.colour[0] = upper;
  VkImageUsageFlags usage =
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
#ifdef PLUS_VULKAN
  usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
#endif
  screens.colour[1] = make_image(device, mem, Width, BottomHeight, usage, 1,
                                 VK_FORMAT_R8G8B8A8_UNORM, 0);
  screens.bottom_depth = make_image(device, mem, Width, BottomHeight,
                                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                    1, VK_FORMAT_D24_UNORM_S8_UINT, 0);
  VkImageView upper_depth = fc.pAttachments[1];
  VkImageView views[] = {screens.colour[1].view, screens.bottom_depth.view};
  fc.height = BottomHeight;
  fc.pAttachments = views;
  CHECK(vkCreateFramebuffer(device, &fc, NULL, &screens.bottom_fb));

  VkAttachmentDescription colour = {
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .finalLayout = panel_export ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                  : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {.colorAttachmentCount = 1,
                              .pColorAttachments = &ref};
  VkRenderPassCreateInfo rc = {.sType =
                                   VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                               .attachmentCount = 1,
                               .pAttachments = &colour,
                               .subpassCount = 1,
                               .pSubpasses = &sub};
  CHECK(vkCreateRenderPass(device, &rc, NULL, &screens.pass));
  State copy = {.mode = 4, .depth = 519, .eq = 32774, .ae = 32774, .mask = 15};
  if (!direct_panel)
    screens.pipeline = make_pipeline(device, ctx->layout, screens.pass, copy, 0, 0);
  VkSamplerCreateInfo si = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
  CHECK(vkCreateSampler(device, &si, NULL, &screens.sampler));
  if (!direct_panel) {
    fc.renderPass = screens.pass;
    fc.attachmentCount = 1;
  }
  for (int i = 0; i < 2; ++i) {
    fc.height = i ? BottomHeight : Height;
    for (int j = 0; j < panel_images(i); ++j) {
      screens.output[i][j] =
          make_image(device, mem, Width, fc.height,
                     usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     1, colour.format, panel_export);
      if (panel_export) {
        // Start every exported image in the same ownership state as after
        // a transfer. The guest may first display either saved address.
        VkImageMemoryBarrier init = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = screens.output[i][j].image,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(ctx->cmd[0], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                             0, NULL, 0, NULL, 1, &init);
        ownership(ctx->cmd[0], init.image, ctx->family, 0);
      }
      VkImageView pair[] = {screens.output[i][j].view,
                            i ? screens.bottom_depth.view : upper_depth};
      fc.pAttachments = pair;
      CHECK(vkCreateFramebuffer(device, &fc, NULL, &screens.fb[i][j]));
    }
    VkDescriptorSetAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &layout};
    CHECK(vkAllocateDescriptorSets(device, &alloc, &screens.set[i]));
    VkDescriptorImageInfo image = {screens.sampler, screens.colour[i].view,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo uniform = {ctx->buffer, 0, Block};
    VkWriteDescriptorSet writes[4];
    // Share the draw layout. The transfer shader only reads binding zero.
    for (int j = 0; j < 4; ++j) {
      writes[j] = (VkWriteDescriptorSet){
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstSet = screens.set[i],
          .dstBinding = j,
          .descriptorCount = 1,
          .descriptorType = j == 3 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                                   : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &image,
          .pBufferInfo = &uniform};
    }
    vkUpdateDescriptorSets(device, 4, writes, 0, NULL);
  }
}

static void destroy_screens(VkDevice device) {
  vkDestroyFramebuffer(device, screens.bottom_fb, NULL);
  vkDestroyPipeline(device, screens.pipeline, NULL);
  vkDestroySampler(device, screens.sampler, NULL);
  for (int i = 0; i < 2; ++i) {
    for (int j = 0; j < panel_images(i); ++j) {
      vkDestroyFramebuffer(device, screens.fb[i][j], NULL);
      release_image(device, screens.output[i][j]);
    }
  }
  release_image(device, screens.bottom_depth);
  release_image(device, screens.colour[1]);
  vkDestroyRenderPass(device, screens.pass, NULL);
}

static void transition(VkCommandBuffer cmd, Image image, VkImageLayout old,
                       VkImageLayout next, VkPipelineStageFlags src,
                       VkAccessFlags from, VkPipelineStageFlags dst,
                       VkAccessFlags to) {
  VkImageMemoryBarrier barrier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = from,
      .dstAccessMask = to,
      .oldLayout = old,
      .newLayout = next,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = image.image,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd, src, dst, 0, 0, NULL, 0, NULL, 1, &barrier);
}

static void record_transfer(DrawContext *ctx, int i, int slot) {
  VkCommandBuffer c = ctx->cmd[6 + 2 * i + slot];
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkBeginCommandBuffer(c, &begin));
  VkViewport vp = {0, 0, Width, i ? BottomHeight : Height, 0, 1};
  vkCmdSetViewport(c, 0, 1, &vp);
  transition(c, screens.colour[i], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
  if (panel_export)
    ownership(c, screens.output[i][slot].image, ctx->family, 1);
  VkRenderPassBeginInfo transfer = *ctx->render;
  transfer.renderArea.extent.height = i ? BottomHeight : Height;
  transfer.renderPass = screens.pass;
  transfer.framebuffer = screens.fb[i][slot];
  transfer.clearValueCount = 0;
  vkCmdBeginRenderPass(c, &transfer, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, screens.pipeline);
  uint32_t offset = 0;
  vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, ctx->layout, 0, 1,
                          &screens.set[i], 1, &offset);
  vkCmdDraw(c, 3, 1, 0, 0);
  vkCmdEndRenderPass(c);
  if (panel_export)
    ownership(c, screens.output[i][slot].image, ctx->family, 0);
  CHECK(vkEndCommandBuffer(c));
}

// Before the first transfer to an address, expand its saved BGR8 at the
// same nearest scale as the other screens. No replay reference is used.
static void initial_screen(DrawContext *ctx, int slot[2],
                           const uint8_t *initial[2], int rgba) {
  VkCommandBuffer c = ctx->cmd[0];
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkResetCommandBuffer(c, 0));
  CHECK(vkBeginCommandBuffer(c, &begin));
  for (int i = 0; i < 2; ++i) {
    if (!initial[i])
      continue;
    const uint8_t *bgr = initial[i];
    int h = i ? BottomHeight : Height;
    unsigned offset = i * Width * Height * 4;
    uint8_t *out = (uint8_t *)ctx->pixels + offset;
    if (rgba) {
      // A Vulkan savestate already holds every sample in attachment order.
      memcpy(out, initial[i], Width * h * 4);
    } else {
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < Width; ++x) {
          const int row = direct_panel ? h - 1 - y : y;
          const uint8_t *p = bgr + 3 * ((row / PanelScale) * 240 + x / PanelScale);
          *out++ = p[2];
          *out++ = p[1];
          *out++ = p[0];
          *out++ = 255;
        }
    }
    Image im = screens.output[i][slot[i]];
    if (panel_export)
      ownership(c, im.image, ctx->family, 1);
    transition(c, im,
               panel_export ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                            : VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               panel_export ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                            : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
               0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copy = {
        .bufferOffset = screens.scratch + offset,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {Width, h, 1}};
    vkCmdCopyBufferToImage(c, ctx->buffer, im.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    if (panel_export) {
      VkImageMemoryBarrier release = {
          .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
          .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
          .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
          .newLayout = VK_IMAGE_LAYOUT_GENERAL,
          .srcQueueFamilyIndex = ctx->family,
          .dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT,
          .image = im.image,
          .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
      vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                           NULL, 1, &release);
    } else {
      transition(c, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                 VK_ACCESS_SHADER_READ_BIT);
    }
  }
  CHECK(vkEndCommandBuffer(c));
}
