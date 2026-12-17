/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/*
 * Self-contained Vulkan swapchain post-processor for open MAKO SMAA 1x HIGH
 * (MIT) and MAKO Spatial Scaler 1:1 sharpened reconstruction (GPL-3.0-or-later).
 * Operates completely independently of Lossless.dll and lsfg-vk.
 */
#ifndef NETHERSX2_MAKO_VK_H
#define NETHERSX2_MAKO_VK_H

#ifdef USE_VULKAN

#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MakoVkRuntime MakoVkRuntime;

typedef struct MakoVkCreateInfo {
  VkInstance instance;
  VkPhysicalDevice physical_device;
  VkDevice device;
  VkQueue queue;
  uint32_t queue_family_index;
  PFN_vkGetInstanceProcAddr get_instance_proc_addr;

  VkExtent2D extent;
  VkFormat swapchain_format;
  const VkImage *swapchain_images;
  uint32_t swapchain_image_count;
} MakoVkCreateInfo;

MakoVkRuntime *mako_vk_create(const MakoVkCreateInfo *info);
void mako_vk_destroy(MakoVkRuntime *runtime);

/*
 * Applies enabled MAKO passes to swapchain_images[image_index] in place
 * (leaving the image in VK_IMAGE_LAYOUT_PRESENT_SRC_KHR). On success returns
 * true and writes the semaphore to wait on into *out_done_semaphore.
 */
bool mako_vk_apply(MakoVkRuntime *runtime, VkQueue queue, uint32_t image_index,
                   uint32_t wait_semaphore_count,
                   const VkSemaphore *wait_semaphores, bool smaa_enabled,
                   bool scaler_enabled, float sharpness,
                   VkSemaphore *out_done_semaphore);

#ifdef __cplusplus
}
#endif

#endif /* USE_VULKAN */
#endif /* NETHERSX2_MAKO_VK_H */
