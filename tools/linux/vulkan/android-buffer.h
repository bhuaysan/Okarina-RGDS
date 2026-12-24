#pragma once
// Android allocates the panels. Vulkan imports a dedicated allocation and
// EGL takes its own reference to the same buffer for the final rotated blit.
#include <android/hardware_buffer.h>

VkResult android_cache_open(VkDevice device, const VkPhysicalDeviceProperties *props,
                            VkPipelineCache *out);
void android_cache_save(VkDevice device, VkPipelineCache cache);

static const char *dma_instance_extensions[] = {
    "VK_KHR_get_physical_device_properties2", "VK_KHR_external_memory_capabilities"};
static const char *dma_device_extensions[] = {
    "VK_KHR_external_memory", "VK_KHR_dedicated_allocation",
    "VK_KHR_get_memory_requirements2", "VK_KHR_bind_memory2",
    "VK_KHR_maintenance1", "VK_KHR_sampler_ycbcr_conversion",
    "VK_EXT_queue_family_foreign",
    "VK_ANDROID_external_memory_android_hardware_buffer"};

#define DMA_HANDLE VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID

static void check_export(VkInstance instance, VkPhysicalDevice gpu, VkImageUsageFlags usage) {
  VkPhysicalDeviceExternalImageFormatInfo external = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
      .handleType = DMA_HANDLE};
  VkPhysicalDeviceImageFormatInfo2 info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      .pNext = &external, .format = VK_FORMAT_R8G8B8A8_UNORM,
      .type = VK_IMAGE_TYPE_2D, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage};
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
       VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT);
  TEST(result_props.imageFormatProperties.maxExtent.width >= (unsigned)Width &&
       result_props.imageFormatProperties.maxExtent.height >= (unsigned)Height);
}

static void import_panel(VkDevice device, Image *im, uint32_t w, uint32_t h) {
  AHardwareBuffer_Desc desc = {
      .width = w, .height = h, .layers = 1, .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
      .usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE};
  TEST(!AHardwareBuffer_allocate(&desc, &im->panel));
  PFN_vkGetAndroidHardwareBufferPropertiesANDROID query =
      (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vkGetDeviceProcAddr(
          device, "vkGetAndroidHardwareBufferPropertiesANDROID");
  TEST(query);
  VkAndroidHardwareBufferFormatPropertiesANDROID format = {
      .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
  VkAndroidHardwareBufferPropertiesANDROID props = {
      .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, .pNext = &format};
  CHECK(query(device, im->panel, &props));
  TEST(format.format == VK_FORMAT_R8G8B8A8_UNORM && props.memoryTypeBits);
  VkImportAndroidHardwareBufferInfoANDROID buffer = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
      .buffer = im->panel};
  VkMemoryDedicatedAllocateInfo dedicated = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .pNext = &buffer, .image = im->image};
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &dedicated, .allocationSize = props.allocationSize,
      .memoryTypeIndex = __builtin_ctz(props.memoryTypeBits)};
  CHECK(vkAllocateMemory(device, &ai, NULL, &im->memory));
}

static void export_color(VkDevice device, Image color, ReplayBuffers *out) {
  (void)device;
  out->panel = color.panel;
}
