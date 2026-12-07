#pragma once

#include "render/gpu.hpp"

namespace archipelago::render {

struct GpuImage {
  VkImage image = VK_NULL_HANDLE;
  VmaAllocation allocation = nullptr;
  VkImageView view = VK_NULL_HANDLE;
};

struct GpuBuffer {
  VkBuffer buffer = VK_NULL_HANDLE;
  VmaAllocation allocation = nullptr;
  void* mapped = nullptr;
  VkDeviceSize size = 0;
};

GpuImage createImage(Gpu& gpu, VkFormat format, VkExtent2D size, VkSampleCountFlagBits samples, VkImageUsageFlags usage,
                     VkImageAspectFlags aspect);
void destroyImage(Gpu& gpu, GpuImage& image);

// A buffer the CPU can write (or, with HOST_ACCESS_RANDOM, read), mapped for its whole life.
GpuBuffer createBuffer(Gpu& gpu, VkDeviceSize size, VkBufferUsageFlags usage, VmaAllocationCreateFlags hostAccess);
void destroyBuffer(Gpu& gpu, GpuBuffer& buffer);

void imageBarrier(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess);

}  // namespace archipelago::render
