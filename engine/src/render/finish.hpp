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
    glm::vec4 finish;    // x: 1 to expose and tone map; y: seconds since the start, which move the glare; z: the frame's number;
                         // w: the sun's radius, in radians
    glm::vec4 exposure;  // y: 1 to settle at once; z: seconds since the last frame; w: compensation
    glm::vec4 sun;       // xy: where the sun is in the picture (0 to 1); z: the picture's height in degrees; w: 1 if ahead
    glm::vec4 horizon;   // x: the sun's height above the horizon the camera sees, in degrees; y: how much of clouds' light the measure counts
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
  void createGlare();

  Gpu& gpu_;
  VkFormat outputFormat_;
  VkSampler sampler_ = VK_NULL_HANDLE;
  // The patterns of glare around a bright light (see glare.hpp), the eye a moment apart in each.
  static constexpr std::uint32_t kGlareFrames = 8;
  GpuImage glare_;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline exposurePipeline_ = VK_NULL_HANDLE, finishPipeline_ = VK_NULL_HANDLE;
};

}  // namespace archipelago::render
