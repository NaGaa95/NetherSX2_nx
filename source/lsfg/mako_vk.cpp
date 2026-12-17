/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */

#include "mako_vk.h"

#ifdef USE_VULKAN

#include "mako_smaa_tables.h"
#include "mako_vk_shaders.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace {

struct DeviceFuncs {
  PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties{};
  PFN_vkGetPhysicalDeviceFormatProperties GetPhysicalDeviceFormatProperties{};
  PFN_vkDeviceWaitIdle DeviceWaitIdle{};
  PFN_vkCreateCommandPool CreateCommandPool{};
  PFN_vkDestroyCommandPool DestroyCommandPool{};
  PFN_vkAllocateCommandBuffers AllocateCommandBuffers{};
  PFN_vkResetCommandBuffer ResetCommandBuffer{};
  PFN_vkBeginCommandBuffer BeginCommandBuffer{};
  PFN_vkEndCommandBuffer EndCommandBuffer{};
  PFN_vkQueueSubmit QueueSubmit{};
  PFN_vkCreateFence CreateFence{};
  PFN_vkDestroyFence DestroyFence{};
  PFN_vkWaitForFences WaitForFences{};
  PFN_vkResetFences ResetFences{};
  PFN_vkCreateSemaphore CreateSemaphore{};
  PFN_vkDestroySemaphore DestroySemaphore{};
  PFN_vkCreateImage CreateImage{};
  PFN_vkDestroyImage DestroyImage{};
  PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements{};
  PFN_vkAllocateMemory AllocateMemory{};
  PFN_vkFreeMemory FreeMemory{};
  PFN_vkBindImageMemory BindImageMemory{};
  PFN_vkCreateImageView CreateImageView{};
  PFN_vkDestroyImageView DestroyImageView{};
  PFN_vkCreateBuffer CreateBuffer{};
  PFN_vkDestroyBuffer DestroyBuffer{};
  PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements{};
  PFN_vkBindBufferMemory BindBufferMemory{};
  PFN_vkMapMemory MapMemory{};
  PFN_vkUnmapMemory UnmapMemory{};
  PFN_vkCreateSampler CreateSampler{};
  PFN_vkDestroySampler DestroySampler{};
  PFN_vkCreateShaderModule CreateShaderModule{};
  PFN_vkDestroyShaderModule DestroyShaderModule{};
  PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout{};
  PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout{};
  PFN_vkCreateDescriptorPool CreateDescriptorPool{};
  PFN_vkDestroyDescriptorPool DestroyDescriptorPool{};
  PFN_vkAllocateDescriptorSets AllocateDescriptorSets{};
  PFN_vkUpdateDescriptorSets UpdateDescriptorSets{};
  PFN_vkCreatePipelineLayout CreatePipelineLayout{};
  PFN_vkDestroyPipelineLayout DestroyPipelineLayout{};
  PFN_vkCreateComputePipelines CreateComputePipelines{};
  PFN_vkDestroyPipeline DestroyPipeline{};
  PFN_vkCmdPipelineBarrier CmdPipelineBarrier{};
  PFN_vkCmdCopyImage CmdCopyImage{};
  PFN_vkCmdBlitImage CmdBlitImage{};
  PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage{};
  PFN_vkCmdBindPipeline CmdBindPipeline{};
  PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets{};
  PFN_vkCmdPushConstants CmdPushConstants{};
  PFN_vkCmdDispatch CmdDispatch{};
};

struct OwnedImage {
  VkImage image{VK_NULL_HANDLE};
  VkDeviceMemory memory{VK_NULL_HANDLE};
  VkImageView view{VK_NULL_HANDLE};
};

struct FrameSlot {
  VkCommandBuffer cmd{VK_NULL_HANDLE};
  VkFence fence{VK_NULL_HANDLE};
  VkSemaphore done{VK_NULL_HANDLE};
  bool pending{false};
};

struct MakoScalePushConstants {
  int32_t src_offset[2];
  int32_t src_size[2];
  int32_t dst_size[2];
  float sharpness;
  float pad0;
};

VkImageMemoryBarrier makeBarrier(VkImage image, VkAccessFlags srcAccess,
                                 VkAccessFlags dstAccess,
                                 VkImageLayout oldLayout,
                                 VkImageLayout newLayout) {
  VkImageMemoryBarrier b{};
  b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  b.srcAccessMask = srcAccess;
  b.dstAccessMask = dstAccess;
  b.oldLayout = oldLayout;
  b.newLayout = newLayout;
  b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = image;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  return b;
}

} // namespace

struct MakoVkRuntime {
  VkPhysicalDevice physicalDevice{VK_NULL_HANDLE};
  VkDevice device{VK_NULL_HANDLE};
  VkQueue queue{VK_NULL_HANDLE};
  VkExtent2D extent{};
  bool useBlit{false};
  DeviceFuncs fn{};
  VkPhysicalDeviceMemoryProperties memProps{};
  std::vector<VkImage> swapchainImages;

  VkCommandPool cmdPool{VK_NULL_HANDLE};
  VkDescriptorPool descPool{VK_NULL_HANDLE};
  VkSampler linearSampler{VK_NULL_HANDLE};
  VkSampler pointSampler{VK_NULL_HANDLE};

  OwnedImage bufA;
  OwnedImage bufB;
  OwnedImage edges;
  OwnedImage weights;
  OwnedImage areaLut;
  OwnedImage searchLut;

  VkDescriptorSetLayout dslScale{VK_NULL_HANDLE};
  VkPipelineLayout plScale{VK_NULL_HANDLE};
  VkPipeline pipeScale{VK_NULL_HANDLE};
  VkDescriptorSet dsScaleAtoB{VK_NULL_HANDLE};
  VkDescriptorSet dsScaleBtoA{VK_NULL_HANDLE};

  VkDescriptorSetLayout dslSmaaEdges{VK_NULL_HANDLE};
  VkPipelineLayout plSmaaEdges{VK_NULL_HANDLE};
  VkPipeline pipeSmaaEdges{VK_NULL_HANDLE};
  VkDescriptorSet dsSmaaEdges{VK_NULL_HANDLE};

  VkDescriptorSetLayout dslSmaaWeights{VK_NULL_HANDLE};
  VkPipelineLayout plSmaaWeights{VK_NULL_HANDLE};
  VkPipeline pipeSmaaWeights{VK_NULL_HANDLE};
  VkDescriptorSet dsSmaaWeights{VK_NULL_HANDLE};

  VkDescriptorSetLayout dslSmaaBlend{VK_NULL_HANDLE};
  VkPipelineLayout plSmaaBlend{VK_NULL_HANDLE};
  VkPipeline pipeSmaaBlend{VK_NULL_HANDLE};
  VkDescriptorSet dsSmaaBlend{VK_NULL_HANDLE};

  bool smaaReady{false};
  bool smaaFailed{false};

  std::vector<FrameSlot> slots;
  size_t slotCursor{0};

  ~MakoVkRuntime() { cleanup(); }

  void destroyImage(OwnedImage &img) {
    if (img.view) fn.DestroyImageView(device, img.view, nullptr);
    if (img.image) fn.DestroyImage(device, img.image, nullptr);
    if (img.memory) fn.FreeMemory(device, img.memory, nullptr);
    img = {};
  }

  void cleanup() {
    if (!device) return;
    if (fn.DeviceWaitIdle) (void)fn.DeviceWaitIdle(device);
    for (auto &s : slots) {
      if (s.fence && fn.DestroyFence) fn.DestroyFence(device, s.fence, nullptr);
      if (s.done && fn.DestroySemaphore) fn.DestroySemaphore(device, s.done, nullptr);
    }
    slots.clear();
    if (fn.DestroyPipeline) {
      if (pipeScale) fn.DestroyPipeline(device, pipeScale, nullptr);
      if (pipeSmaaEdges) fn.DestroyPipeline(device, pipeSmaaEdges, nullptr);
      if (pipeSmaaWeights) fn.DestroyPipeline(device, pipeSmaaWeights, nullptr);
      if (pipeSmaaBlend) fn.DestroyPipeline(device, pipeSmaaBlend, nullptr);
    }
    if (fn.DestroyPipelineLayout) {
      if (plScale) fn.DestroyPipelineLayout(device, plScale, nullptr);
      if (plSmaaEdges) fn.DestroyPipelineLayout(device, plSmaaEdges, nullptr);
      if (plSmaaWeights) fn.DestroyPipelineLayout(device, plSmaaWeights, nullptr);
      if (plSmaaBlend) fn.DestroyPipelineLayout(device, plSmaaBlend, nullptr);
    }
    if (fn.DestroyDescriptorSetLayout) {
      if (dslScale) fn.DestroyDescriptorSetLayout(device, dslScale, nullptr);
      if (dslSmaaEdges) fn.DestroyDescriptorSetLayout(device, dslSmaaEdges, nullptr);
      if (dslSmaaWeights) fn.DestroyDescriptorSetLayout(device, dslSmaaWeights, nullptr);
      if (dslSmaaBlend) fn.DestroyDescriptorSetLayout(device, dslSmaaBlend, nullptr);
    }
    if (descPool && fn.DestroyDescriptorPool)
      fn.DestroyDescriptorPool(device, descPool, nullptr);
    if (fn.DestroySampler) {
      if (linearSampler) fn.DestroySampler(device, linearSampler, nullptr);
      if (pointSampler) fn.DestroySampler(device, pointSampler, nullptr);
    }
    if (fn.DestroyImageView && fn.DestroyImage && fn.FreeMemory) {
      destroyImage(bufA);
      destroyImage(bufB);
      destroyImage(edges);
      destroyImage(weights);
      destroyImage(areaLut);
      destroyImage(searchLut);
    }
    if (cmdPool && fn.DestroyCommandPool)
      fn.DestroyCommandPool(device, cmdPool, nullptr);
    device = VK_NULL_HANDLE;
  }

  uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags required) const {
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
      if ((typeBits & (1u << i)) &&
          (memProps.memoryTypes[i].propertyFlags & required) == required)
        return i;
    }
    return UINT32_MAX;
  }

  bool createImage(uint32_t w, uint32_t h, VkImageUsageFlags usage, OwnedImage &out) {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (fn.CreateImage(device, &ici, nullptr, &out.image) != VK_SUCCESS)
      return false;

    VkMemoryRequirements req{};
    fn.GetImageMemoryRequirements(device, out.image, &req);
    uint32_t memType = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memType == UINT32_MAX) memType = findMemoryType(req.memoryTypeBits, 0);
    if (memType == UINT32_MAX) {
      destroyImage(out);
      return false;
    }
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memType;
    if (fn.AllocateMemory(device, &mai, nullptr, &out.memory) != VK_SUCCESS ||
        fn.BindImageMemory(device, out.image, out.memory, 0) != VK_SUCCESS) {
      destroyImage(out);
      return false;
    }

    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = out.image;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ivci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (fn.CreateImageView(device, &ivci, nullptr, &out.view) != VK_SUCCESS) {
      destroyImage(out);
      return false;
    }
    return true;
  }

  bool createSampler(VkFilter filter, VkSampler &out) {
    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = filter;
    sci.minFilter = filter;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 1.0f;
    return fn.CreateSampler(device, &sci, nullptr, &out) == VK_SUCCESS;
  }

  bool createPipeline(const uint32_t *code, size_t codeBytes, uint32_t sampledCount,
                      uint32_t pushBytes, VkDescriptorSetLayout &dsl,
                      VkPipelineLayout &pl, VkPipeline &pipe) {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    bindings.reserve(sampledCount + 1u);
    for (uint32_t i = 0; i < sampledCount; ++i) {
      VkDescriptorSetLayoutBinding b{};
      b.binding = i;
      b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b.descriptorCount = 1;
      b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
      bindings.push_back(b);
    }
    {
      VkDescriptorSetLayoutBinding b{};
      b.binding = sampledCount;
      b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
      b.descriptorCount = 1;
      b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
      bindings.push_back(b);
    }

    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = static_cast<uint32_t>(bindings.size());
    dslci.pBindings = bindings.data();
    if (fn.CreateDescriptorSetLayout(device, &dslci, nullptr, &dsl) != VK_SUCCESS)
      return false;

    VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, pushBytes};
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &dsl;
    if (pushBytes > 0) {
      plci.pushConstantRangeCount = 1;
      plci.pPushConstantRanges = &pcr;
    }
    if (fn.CreatePipelineLayout(device, &plci, nullptr, &pl) != VK_SUCCESS)
      return false;

    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = codeBytes;
    smci.pCode = code;
    VkShaderModule mod{VK_NULL_HANDLE};
    if (fn.CreateShaderModule(device, &smci, nullptr, &mod) != VK_SUCCESS)
      return false;

    VkComputePipelineCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = mod;
    cpci.stage.pName = "main";
    cpci.layout = pl;
    const VkResult r = fn.CreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpci, nullptr, &pipe);
    fn.DestroyShaderModule(device, mod, nullptr);
    return r == VK_SUCCESS;
  }

  bool allocSet(VkDescriptorSetLayout layout, VkDescriptorSet &out) {
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    return fn.AllocateDescriptorSets(device, &ai, &out) == VK_SUCCESS;
  }

  void writeSet(VkDescriptorSet ds,
                const std::vector<std::pair<VkImageView, VkSampler>> &sampleds,
                VkImageView storage) {
    std::vector<VkDescriptorImageInfo> infos;
    infos.reserve(sampleds.size() + 1u);
    for (const auto &[v, s] : sampleds)
      infos.push_back({s, v, VK_IMAGE_LAYOUT_GENERAL});
    infos.push_back({VK_NULL_HANDLE, storage, VK_IMAGE_LAYOUT_GENERAL});

    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(infos.size());
    for (size_t i = 0; i < sampleds.size(); ++i) {
      VkWriteDescriptorSet w{};
      w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w.dstSet = ds;
      w.dstBinding = static_cast<uint32_t>(i);
      w.descriptorCount = 1;
      w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      w.pImageInfo = &infos[i];
      writes.push_back(w);
    }
    {
      VkWriteDescriptorSet w{};
      w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w.dstSet = ds;
      w.dstBinding = static_cast<uint32_t>(sampleds.size());
      w.descriptorCount = 1;
      w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
      w.pImageInfo = &infos.back();
      writes.push_back(w);
    }
    fn.UpdateDescriptorSets(device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
  }

  bool uploadLut(uint32_t w, uint32_t h, const uint8_t *rgba, OwnedImage &out) {
    if (!createImage(w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, out))
      return false;

    const VkDeviceSize bytes = VkDeviceSize(w) * h * 4u;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer staging{VK_NULL_HANDLE};
    VkDeviceMemory stagingMem{VK_NULL_HANDLE};
    if (fn.CreateBuffer(device, &bci, nullptr, &staging) != VK_SUCCESS)
      return false;

    auto cleanupStaging = [&]() {
      if (staging) fn.DestroyBuffer(device, staging, nullptr);
      if (stagingMem) fn.FreeMemory(device, stagingMem, nullptr);
    };

    VkMemoryRequirements req{};
    fn.GetBufferMemoryRequirements(device, staging, &req);
    const uint32_t memType = findMemoryType(
        req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (memType == UINT32_MAX) {
      cleanupStaging();
      return false;
    }
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memType;
    if (fn.AllocateMemory(device, &mai, nullptr, &stagingMem) != VK_SUCCESS ||
        fn.BindBufferMemory(device, staging, stagingMem, 0) != VK_SUCCESS) {
      cleanupStaging();
      return false;
    }
    void *mapped = nullptr;
    if (fn.MapMemory(device, stagingMem, 0, bytes, 0, &mapped) != VK_SUCCESS) {
      cleanupStaging();
      return false;
    }
    std::memcpy(mapped, rgba, size_t(bytes));
    fn.UnmapMemory(device, stagingMem);

    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    VkCommandBuffer cmd{VK_NULL_HANDLE};
    if (fn.AllocateCommandBuffers(device, &cbai, &cmd) != VK_SUCCESS) {
      cleanupStaging();
      return false;
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    fn.BeginCommandBuffer(cmd, &bi);
    VkImageMemoryBarrier toDst = makeBarrier(
        out.image, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    fn.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    fn.CmdCopyBufferToImage(cmd, staging, out.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    VkImageMemoryBarrier toGen = makeBarrier(
        out.image, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
    fn.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGen);
    fn.EndCommandBuffer(cmd);

    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence{VK_NULL_HANDLE};
    if (fn.CreateFence(device, &fci, nullptr, &fence) != VK_SUCCESS) {
      cleanupStaging();
      return false;
    }
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    const bool submitted = fn.QueueSubmit(queue, 1, &si, fence) == VK_SUCCESS;
    if (submitted)
      (void)fn.WaitForFences(device, 1, &fence, VK_TRUE, 5000000000ULL);
    fn.DestroyFence(device, fence, nullptr);
    cleanupStaging();
    return submitted;
  }

  bool ensureSmaaResources() {
    if (smaaReady) return true;
    if (smaaFailed) return false;

    const uint32_t aw = mako::layer::embedded::smaaAreaTableWidth;
    const uint32_t ah = mako::layer::embedded::smaaAreaTableHeight;
    std::vector<uint8_t> areaRgba(size_t(aw) * ah * 4u);
    for (uint32_t i = 0; i < aw * ah; ++i) {
      areaRgba[i * 4u + 0u] = mako::layer::embedded::smaaAreaTable[i * 2u + 0u];
      areaRgba[i * 4u + 1u] = mako::layer::embedded::smaaAreaTable[i * 2u + 1u];
      areaRgba[i * 4u + 2u] = 0u;
      areaRgba[i * 4u + 3u] = 255u;
    }
    const uint32_t sw = mako::layer::embedded::smaaSearchTableWidth;
    const uint32_t sh = mako::layer::embedded::smaaSearchTableHeight;
    std::vector<uint8_t> searchRgba(size_t(sw) * sh * 4u);
    for (uint32_t i = 0; i < sw * sh; ++i) {
      searchRgba[i * 4u + 0u] = mako::layer::embedded::smaaSearchTable[i];
      searchRgba[i * 4u + 1u] = 0u;
      searchRgba[i * 4u + 2u] = 0u;
      searchRgba[i * 4u + 3u] = 255u;
    }

    const VkImageUsageFlags rwUsage =
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    if (!createImage(extent.width, extent.height, rwUsage, edges) ||
        !createImage(extent.width, extent.height, rwUsage, weights) ||
        !uploadLut(aw, ah, areaRgba.data(), areaLut) ||
        !uploadLut(sw, sh, searchRgba.data(), searchLut) ||
        !createPipeline(mako::vk_embedded::kMakoSmaaEdgesSpv,
                        sizeof(mako::vk_embedded::kMakoSmaaEdgesSpv), 1, 0,
                        dslSmaaEdges, plSmaaEdges, pipeSmaaEdges) ||
        !createPipeline(mako::vk_embedded::kMakoSmaaWeightsSpv,
                        sizeof(mako::vk_embedded::kMakoSmaaWeightsSpv), 3, 0,
                        dslSmaaWeights, plSmaaWeights, pipeSmaaWeights) ||
        !createPipeline(mako::vk_embedded::kMakoSmaaBlendSpv,
                        sizeof(mako::vk_embedded::kMakoSmaaBlendSpv), 2, 0,
                        dslSmaaBlend, plSmaaBlend, pipeSmaaBlend) ||
        !allocSet(dslSmaaEdges, dsSmaaEdges) ||
        !allocSet(dslSmaaWeights, dsSmaaWeights) ||
        !allocSet(dslSmaaBlend, dsSmaaBlend)) {
      smaaFailed = true;
      return false;
    }

    writeSet(dsSmaaEdges, {{bufA.view, pointSampler}}, edges.view);
    writeSet(dsSmaaWeights,
             {{edges.view, linearSampler}, {areaLut.view, linearSampler}, {searchLut.view, pointSampler}},
             weights.view);
    writeSet(dsSmaaBlend, {{bufA.view, linearSampler}, {weights.view, linearSampler}}, bufB.view);
    smaaReady = true;
    return true;
  }

  void copyOrBlit(VkCommandBuffer cmd, VkImage src, VkImage dst) const {
    if (useBlit) {
      VkImageBlit region{};
      region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.srcOffsets[1] = {int32_t(extent.width), int32_t(extent.height), 1};
      region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.dstOffsets[1] = {int32_t(extent.width), int32_t(extent.height), 1};
      fn.CmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
    } else {
      VkImageCopy region{};
      region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.extent = {extent.width, extent.height, 1};
      fn.CmdCopyImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }
  }

  bool init(const MakoVkCreateInfo &info) {
    if (!info.instance || !info.physical_device || !info.device || !info.queue ||
        info.queue_family_index == VK_QUEUE_FAMILY_IGNORED ||
        !info.get_instance_proc_addr || !info.swapchain_images ||
        !info.swapchain_image_count || !info.extent.width || !info.extent.height)
      return false;

    auto gipa = info.get_instance_proc_addr;
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        gipa(info.instance, "vkGetDeviceProcAddr"));
    if (!gdpa) return false;

    fn.GetPhysicalDeviceMemoryProperties =
        reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
            gipa(info.instance, "vkGetPhysicalDeviceMemoryProperties"));
    fn.GetPhysicalDeviceFormatProperties =
        reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties>(
            gipa(info.instance, "vkGetPhysicalDeviceFormatProperties"));
#define LOAD_DF(name) fn.name = reinterpret_cast<PFN_vk##name>(gdpa(info.device, "vk" #name)); \
    if (!fn.name) return false
    LOAD_DF(DeviceWaitIdle);
    LOAD_DF(CreateCommandPool);
    LOAD_DF(DestroyCommandPool);
    LOAD_DF(AllocateCommandBuffers);
    LOAD_DF(ResetCommandBuffer);
    LOAD_DF(BeginCommandBuffer);
    LOAD_DF(EndCommandBuffer);
    LOAD_DF(QueueSubmit);
    LOAD_DF(CreateFence);
    LOAD_DF(DestroyFence);
    LOAD_DF(WaitForFences);
    LOAD_DF(ResetFences);
    LOAD_DF(CreateSemaphore);
    LOAD_DF(DestroySemaphore);
    LOAD_DF(CreateImage);
    LOAD_DF(DestroyImage);
    LOAD_DF(GetImageMemoryRequirements);
    LOAD_DF(AllocateMemory);
    LOAD_DF(FreeMemory);
    LOAD_DF(BindImageMemory);
    LOAD_DF(CreateImageView);
    LOAD_DF(DestroyImageView);
    LOAD_DF(CreateBuffer);
    LOAD_DF(DestroyBuffer);
    LOAD_DF(GetBufferMemoryRequirements);
    LOAD_DF(BindBufferMemory);
    LOAD_DF(MapMemory);
    LOAD_DF(UnmapMemory);
    LOAD_DF(CreateSampler);
    LOAD_DF(DestroySampler);
    LOAD_DF(CreateShaderModule);
    LOAD_DF(DestroyShaderModule);
    LOAD_DF(CreateDescriptorSetLayout);
    LOAD_DF(DestroyDescriptorSetLayout);
    LOAD_DF(CreateDescriptorPool);
    LOAD_DF(DestroyDescriptorPool);
    LOAD_DF(AllocateDescriptorSets);
    LOAD_DF(UpdateDescriptorSets);
    LOAD_DF(CreatePipelineLayout);
    LOAD_DF(DestroyPipelineLayout);
    LOAD_DF(CreateComputePipelines);
    LOAD_DF(DestroyPipeline);
    LOAD_DF(CmdPipelineBarrier);
    LOAD_DF(CmdCopyImage);
    LOAD_DF(CmdBlitImage);
    LOAD_DF(CmdCopyBufferToImage);
    LOAD_DF(CmdBindPipeline);
    LOAD_DF(CmdBindDescriptorSets);
    LOAD_DF(CmdPushConstants);
    LOAD_DF(CmdDispatch);
#undef LOAD_DF
    if (!fn.GetPhysicalDeviceMemoryProperties || !fn.GetPhysicalDeviceFormatProperties)
      return false;

    if (info.swapchain_format == VK_FORMAT_R8G8B8A8_UNORM ||
        info.swapchain_format == VK_FORMAT_R8G8B8A8_SRGB) {
      useBlit = false;
    } else if (info.swapchain_format == VK_FORMAT_B8G8R8A8_UNORM ||
               info.swapchain_format == VK_FORMAT_B8G8R8A8_SRGB) {
      VkFormatProperties srcProps{};
      VkFormatProperties dstProps{};
      fn.GetPhysicalDeviceFormatProperties(info.physical_device, info.swapchain_format, &srcProps);
      fn.GetPhysicalDeviceFormatProperties(info.physical_device, VK_FORMAT_R8G8B8A8_UNORM, &dstProps);
      const VkFormatFeatureFlags need =
          VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
      if ((srcProps.optimalTilingFeatures & need) != need ||
          (dstProps.optimalTilingFeatures & need) != need)
        return false;
      useBlit = true;
    } else {
      return false;
    }

    physicalDevice = info.physical_device;
    device = info.device;
    queue = info.queue;
    extent = info.extent;
    swapchainImages.assign(info.swapchain_images,
                           info.swapchain_images + info.swapchain_image_count);
    fn.GetPhysicalDeviceMemoryProperties(physicalDevice, &memProps);

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = info.queue_family_index;
    if (fn.CreateCommandPool(device, &cpci, nullptr, &cmdPool) != VK_SUCCESS)
      return false;

    const VkImageUsageFlags ioUsage =
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    if (!createImage(extent.width, extent.height, ioUsage, bufA) ||
        !createImage(extent.width, extent.height, ioUsage, bufB) ||
        !createSampler(VK_FILTER_LINEAR, linearSampler) ||
        !createSampler(VK_FILTER_NEAREST, pointSampler))
      return false;

    const std::array<VkDescriptorPoolSize, 2> poolSizes{{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 10},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 6},
    }};
    VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 6;
    dpci.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    dpci.pPoolSizes = poolSizes.data();
    if (fn.CreateDescriptorPool(device, &dpci, nullptr, &descPool) != VK_SUCCESS)
      return false;

    if (!createPipeline(mako::vk_embedded::kMakoScaleSpv,
                        sizeof(mako::vk_embedded::kMakoScaleSpv), 1,
                        sizeof(MakoScalePushConstants), dslScale, plScale, pipeScale) ||
        !allocSet(dslScale, dsScaleAtoB) ||
        !allocSet(dslScale, dsScaleBtoA))
      return false;

    writeSet(dsScaleAtoB, {{bufA.view, linearSampler}}, bufB.view);
    writeSet(dsScaleBtoA, {{bufB.view, linearSampler}}, bufA.view);

    const size_t slotCount = std::max<size_t>(swapchainImages.size(), 3);
    slots.resize(slotCount);
    for (auto &s : slots) {
      VkCommandBufferAllocateInfo cbai{};
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = cmdPool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 1;
      VkFenceCreateInfo fci{};
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VkSemaphoreCreateInfo sci{};
      sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      if (fn.AllocateCommandBuffers(device, &cbai, &s.cmd) != VK_SUCCESS ||
          fn.CreateFence(device, &fci, nullptr, &s.fence) != VK_SUCCESS ||
          fn.CreateSemaphore(device, &sci, nullptr, &s.done) != VK_SUCCESS)
        return false;
    }
    return true;
  }

  bool apply(VkQueue presentQueue, uint32_t imageIndex, uint32_t waitCount,
             const VkSemaphore *waitSems, bool smaaEnabled, bool scalerEnabled,
             float sharpness, VkSemaphore *outDone) {
    if (presentQueue != queue || imageIndex >= swapchainImages.size() || !outDone)
      return false;
    if (smaaEnabled && !ensureSmaaResources())
      smaaEnabled = false;
    if (!smaaEnabled && !scalerEnabled)
      return false;

    FrameSlot &slot = slots[slotCursor++ % slots.size()];
    if (slot.pending) {
      if (fn.WaitForFences(device, 1, &slot.fence, VK_TRUE, 5000000000ULL) != VK_SUCCESS)
        return false;
      slot.pending = false;
    }
    fn.ResetFences(device, 1, &slot.fence);
    fn.ResetCommandBuffer(slot.cmd, 0);

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (fn.BeginCommandBuffer(slot.cmd, &bi) != VK_SUCCESS)
      return false;

    const VkImage scImg = swapchainImages[imageIndex];
    const uint32_t gx = (extent.width + 7u) / 8u;
    const uint32_t gy = (extent.height + 7u) / 8u;

    {
      const std::array<VkImageMemoryBarrier, 2> pre{{
          makeBarrier(scImg, VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                      VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
          makeBarrier(bufA.image, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL),
      }};
      fn.CmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                            static_cast<uint32_t>(pre.size()), pre.data());
    }
    copyOrBlit(slot.cmd, scImg, bufA.image);

    {
      std::vector<VkImageMemoryBarrier> toCompute;
      toCompute.push_back(makeBarrier(
          bufA.image, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL));
      toCompute.push_back(makeBarrier(
          bufB.image, 0, VK_ACCESS_SHADER_WRITE_BIT,
          VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL));
      if (smaaEnabled) {
        toCompute.push_back(makeBarrier(
            edges.image, 0, VK_ACCESS_SHADER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL));
        toCompute.push_back(makeBarrier(
            weights.image, 0, VK_ACCESS_SHADER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL));
      }
      fn.CmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
                            static_cast<uint32_t>(toCompute.size()), toCompute.data());
    }

    bool resultIsB = false;
    if (smaaEnabled) {
      fn.CmdBindPipeline(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeSmaaEdges);
      fn.CmdBindDescriptorSets(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plSmaaEdges,
                               0, 1, &dsSmaaEdges, 0, nullptr);
      fn.CmdDispatch(slot.cmd, gx, gy, 1);

      const VkImageMemoryBarrier b1 = makeBarrier(
          edges.image, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
          VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
      fn.CmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b1);

      fn.CmdBindPipeline(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeSmaaWeights);
      fn.CmdBindDescriptorSets(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plSmaaWeights,
                               0, 1, &dsSmaaWeights, 0, nullptr);
      fn.CmdDispatch(slot.cmd, gx, gy, 1);

      const VkImageMemoryBarrier b2 = makeBarrier(
          weights.image, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
          VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
      fn.CmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b2);

      fn.CmdBindPipeline(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeSmaaBlend);
      fn.CmdBindDescriptorSets(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plSmaaBlend,
                               0, 1, &dsSmaaBlend, 0, nullptr);
      fn.CmdDispatch(slot.cmd, gx, gy, 1);
      resultIsB = true;
    }

    if (scalerEnabled) {
      if (resultIsB) {
        const std::array<VkImageMemoryBarrier, 2> swapBarriers{{
            makeBarrier(bufB.image, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(bufA.image, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL),
        }};
        fn.CmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
                              static_cast<uint32_t>(swapBarriers.size()), swapBarriers.data());
      }
      const MakoScalePushConstants pc{
          {0, 0},
          {int32_t(extent.width), int32_t(extent.height)},
          {int32_t(extent.width), int32_t(extent.height)},
          std::clamp(sharpness, 0.0f, 1.0f),
          0.0f,
      };
      fn.CmdBindPipeline(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeScale);
      const VkDescriptorSet ds = resultIsB ? dsScaleBtoA : dsScaleAtoB;
      fn.CmdBindDescriptorSets(slot.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plScale,
                               0, 1, &ds, 0, nullptr);
      fn.CmdPushConstants(slot.cmd, plScale, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
      fn.CmdDispatch(slot.cmd, gx, gy, 1);
      resultIsB = !resultIsB;
    }

    const VkImage outImg = resultIsB ? bufB.image : bufA.image;
    {
      const std::array<VkImageMemoryBarrier, 2> toCopy{{
          makeBarrier(outImg, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                      VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
          makeBarrier(scImg, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL),
      }};
      fn.CmdPipelineBarrier(slot.cmd,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                            static_cast<uint32_t>(toCopy.size()), toCopy.data());
    }
    copyOrBlit(slot.cmd, outImg, scImg);
    {
      const VkImageMemoryBarrier toPresent = makeBarrier(
          scImg, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT,
          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
      fn.CmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr,
                            1, &toPresent);
    }

    if (fn.EndCommandBuffer(slot.cmd) != VK_SUCCESS)
      return false;

    std::vector<VkPipelineStageFlags> waitStages(waitCount, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = waitCount;
    si.pWaitSemaphores = waitCount ? waitSems : nullptr;
    si.pWaitDstStageMask = waitCount ? waitStages.data() : nullptr;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &slot.cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &slot.done;
    if (fn.QueueSubmit(queue, 1, &si, slot.fence) != VK_SUCCESS)
      return false;

    slot.pending = true;
    *outDone = slot.done;
    return true;
  }
};

extern "C" MakoVkRuntime *mako_vk_create(const MakoVkCreateInfo *info) {
  if (!info) return nullptr;
  auto rt = std::make_unique<MakoVkRuntime>();
  if (!rt->init(*info))
    return nullptr;
  return rt.release();
}

extern "C" void mako_vk_destroy(MakoVkRuntime *runtime) {
  delete runtime;
}

extern "C" bool mako_vk_apply(MakoVkRuntime *runtime, VkQueue queue, uint32_t image_index,
                              uint32_t wait_semaphore_count,
                              const VkSemaphore *wait_semaphores, bool smaa_enabled,
                              bool scaler_enabled, float sharpness,
                              VkSemaphore *out_done_semaphore) {
  if (!runtime) return false;
  return runtime->apply(queue, image_index, wait_semaphore_count, wait_semaphores,
                        smaa_enabled, scaler_enabled, sharpness, out_done_semaphore);
}

#endif /* USE_VULKAN */
