#pragma once
#ifdef __ANDROID__
#include "android-buffer.h"
#else
// PanVK on the Plus reports Vulkan 1.0. Enable the dependencies explicitly.
static const char *dma_instance_extensions[] = {
    "VK_KHR_get_physical_device_properties2",
    "VK_KHR_external_memory_capabilities",
    "VK_KHR_external_semaphore_capabilities",
};
static const char *dma_device_extensions[] = {
    "VK_KHR_external_memory",
    "VK_KHR_external_memory_fd",
    "VK_EXT_external_memory_dma_buf",
    "VK_EXT_queue_family_foreign",
    "VK_KHR_bind_memory2",
    "VK_KHR_maintenance1",
    "VK_KHR_get_memory_requirements2",
    "VK_KHR_sampler_ycbcr_conversion",
    "VK_KHR_image_format_list",
    "VK_EXT_image_drm_format_modifier",
    "VK_KHR_dedicated_allocation",
    "VK_KHR_external_semaphore",
    "VK_KHR_external_semaphore_fd",
};

#define DMA_HANDLE VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT
// DRM_FORMAT_MOD_LINEAR is the common modifier for this format on the Plus.
static const uint64_t linear_modifier = 0;

static void check_export(VkInstance instance, VkPhysicalDevice gpu,
                         VkImageUsageFlags usage) {
  VkPhysicalDeviceImageDrmFormatModifierInfoEXT modifier = {
      .sType =
          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
      .drmFormatModifier = linear_modifier,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  VkPhysicalDeviceExternalImageFormatInfo external = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
      .pNext = &modifier,
      .handleType = DMA_HANDLE};
  VkPhysicalDeviceImageFormatInfo2 info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      .pNext = &external,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .type = VK_IMAGE_TYPE_2D,
      .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
      .usage = usage};
  VkExternalImageFormatProperties props = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
  VkImageFormatProperties2 result_props = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &props};
  PFN_vkGetPhysicalDeviceImageFormatProperties2KHR query =
      (PFN_vkGetPhysicalDeviceImageFormatProperties2KHR)vkGetInstanceProcAddr(
          instance, "vkGetPhysicalDeviceImageFormatProperties2KHR");
  TEST(query);
  CHECK(query(gpu, &info, &result_props));
  TEST(props.externalMemoryProperties.externalMemoryFeatures &
       VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT);
  TEST(result_props.imageFormatProperties.maxExtent.width >= Width &&
       result_props.imageFormatProperties.maxExtent.height >= Height);
}

static void export_color(VkDevice device, Image color, ReplayBuffers *out) {
  VkImageSubresource plane = {VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT, 0, 0};
  VkSubresourceLayout layout;
  vkGetImageSubresourceLayout(device, color.image, &plane, &layout);
  TEST(layout.rowPitch >= Width * 4 && layout.rowPitch <= INT32_MAX &&
       layout.offset <= INT32_MAX);
  VkMemoryGetFdInfoKHR info = {.sType =
                                   VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
                               .memory = color.memory,
                               .handleType = DMA_HANDLE};
  PFN_vkGetMemoryFdKHR get_fd =
      (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(device, "vkGetMemoryFdKHR");
  TEST(get_fd);
  CHECK(get_fd(device, &info, &out->fd));
  TEST(out->fd >= 0);
  out->pitch = layout.rowPitch;
  out->offset = layout.offset;
  printf("DMA-BUF linear RGBA8 pitch %d offset %d\n", out->pitch, out->offset);
}

#endif

// GLES uses a different driver. The Vulkan fence and the previous frame's
// glFinish order the two APIs. The release makes the attachment writes visible.
static void ownership(VkCommandBuffer cmd, VkImage image, uint32_t family,
                      int acquire) {
  VkImageMemoryBarrier barrier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = acquire ? 0 : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask = acquire ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0,
      .oldLayout = acquire ? VK_IMAGE_LAYOUT_GENERAL
                           : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .newLayout = acquire ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                           : VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : family,
      .dstQueueFamilyIndex = acquire ? family : VK_QUEUE_FAMILY_FOREIGN_EXT,
      .image = image,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd,
                       acquire ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                               : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       acquire ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                               : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                       0, 0, NULL, 0, NULL, 1, &barrier);
}

#if defined(BOSS_REPLAY) && !defined(__ANDROID__)
static VkSemaphore make_signal(VkInstance instance, VkPhysicalDevice gpu,
                               VkDevice device) {
  PFN_vkGetPhysicalDeviceExternalSemaphorePropertiesKHR query =
      (PFN_vkGetPhysicalDeviceExternalSemaphorePropertiesKHR)
          vkGetInstanceProcAddr(
              instance, "vkGetPhysicalDeviceExternalSemaphorePropertiesKHR");
  TEST(query);
  VkPhysicalDeviceExternalSemaphoreInfo info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO,
      .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
  VkExternalSemaphoreProperties props = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
  query(gpu, &info, &props);
  TEST(props.externalSemaphoreFeatures &
       VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT);
  VkExportSemaphoreCreateInfo external = {
      .sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
      .handleTypes = info.handleType};
  VkSemaphoreCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                              .pNext = &external};
  VkSemaphore signal;
  CHECK(vkCreateSemaphore(device, &ci, NULL, &signal));
  return signal;
}
#endif
