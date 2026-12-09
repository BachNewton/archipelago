#pragma once

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>

namespace archipelago::render {

// Turns the drawn picture, whose light can be brighter than a screen shows, into the one on screen
// (see finish.slang): with an atmosphere, measuring the scene's brightness and adapting the
// exposure to it, then exposing and rolling off highlights; otherwise showing it as it is.
class Finish {
 public:
  // `lighting` is the frame's light (Atmosphere::lighting), which holds the exposure.
  Finish(Gpu& gpu, VkFormat outputFormat, const GpuBuffer& lighting);
  ~Finish();
  Finish(const Finish&) = delete;
  Finish& operator=(const Finish&) = delete;

  // Matches FinishConstants in finish.slang.
  struct Constants {
    glm::vec4 finish;    // x: 1 to expose and tone map; z: the frame's number
    glm::vec4 exposure;  // y: 1 to settle at once; z: seconds since the last frame; w: compensation
  };

  // The drawn picture to read, in the shader-read layout when recorded.
  void setPicture(VkImageView picture);
  // Records measuring the picture and adapting the exposure to it.
  void recordExposure(VkCommandBuffer commands, const Constants& constants);
  // Records drawing the finished picture, inside a rendering pass on the output.
  void recordFinish(VkCommandBuffer commands, const Constants& constants);

  void reloadShader(std::span<const std::uint32_t> spirv);

 private:
  void createPipelines(std::span<const std::uint32_t> spirv);
  void destroyPipelines();

  Gpu& gpu_;
  VkFormat outputFormat_;
  VkSampler sampler_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline exposurePipeline_ = VK_NULL_HANDLE, finishPipeline_ = VK_NULL_HANDLE;
};

}  // namespace archipelago::render
