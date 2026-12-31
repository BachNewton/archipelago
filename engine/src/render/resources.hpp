#pragma once

#include "render/gpu.hpp"

#include <cstdint>
#include <span>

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

// A buffer the CPU can write (or, with HOST_ACCESS_RANDOM, read), mapped for its whole life; with no
// host access (0), one only the GPU reads and writes, never mapped.
GpuBuffer createBuffer(Gpu& gpu, VkDeviceSize size, VkBufferUsageFlags usage, VmaAllocationCreateFlags hostAccess);
void destroyBuffer(Gpu& gpu, GpuBuffer& buffer);

// Makes later work wait for earlier work's writes to memory: buffers, and images whose layout stays.
void memoryBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                   VkAccessFlags2 dstAccess);

// A compute pipeline running `entry` of the shader.
VkPipeline createComputePipeline(Gpu& gpu, std::span<const std::uint32_t> spirv, const char* entry, VkPipelineLayout layout);

void imageBarrier(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess);

}  // namespace archipelago::render
