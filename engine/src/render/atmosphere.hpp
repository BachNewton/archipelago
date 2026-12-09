#pragma once

#include <archipelago/render/scene.hpp>

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace archipelago::render {

// Earth's air, worked out on the GPU for a scene with an atmosphere (Sky::Atmosphere), after
// Hillaire (see atmosphere.slang): how much light gets through it and how much it scatters more
// than once, worked out once; and each frame, the sky as the camera sees it, and the light on the
// ground from the sun, moon and sky, with the exposure the frame is drawn at, in a small buffer
// every shader drawing the frame reads.
class Atmosphere {
 public:
  explicit Atmosphere(Gpu& gpu);
  ~Atmosphere();
  Atmosphere(const Atmosphere&) = delete;
  Atmosphere& operator=(const Atmosphere&) = delete;

  // Matches AirSettings in air.slang.
  struct Settings {
    glm::vec4 sunDirection;
    glm::vec4 sunColor;
    glm::vec4 moonDirection;
    glm::vec4 moonColor;
    glm::vec4 settings;  // x: camera height in meters; y: 1 to settle the exposure at once; z: seconds; w: compensation
  };

  // Records working out this frame's sky and light, ready for the shaders drawing it.
  void record(VkCommandBuffer commands, const Settings& settings);

  void reloadShader(std::span<const std::uint32_t> spirv);

  // For the shaders drawing the scene, all in the general layout: how much light gets through the
  // air, and the sky from the camera; and the frame's light (Lighting in air.slang).
  VkImageView transmittance() const { return transmittance_.view; }
  VkImageView skyView() const { return skyView_.view; }
  VkSampler sampler() const { return sampler_; }
  const GpuBuffer& lighting() const { return lighting_; }

 private:
  void createPipelines(std::span<const std::uint32_t> spirv);
  void destroyPipelines();
  void computeOnce();

  Gpu& gpu_;
  GpuImage transmittance_, multiple_, skyView_;
  VkSampler sampler_ = VK_NULL_HANDLE;
  GpuBuffer lighting_;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline transmittancePipeline_ = VK_NULL_HANDLE, multiplePipeline_ = VK_NULL_HANDLE;
  VkPipeline skyViewPipeline_ = VK_NULL_HANDLE, skyLightPipeline_ = VK_NULL_HANDLE;
};

}  // namespace archipelago::render
