#pragma once

#include <archipelago/render/scene.hpp>

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace archipelago::render {

// Draws a scene's water (see water.slang): a mesh of rings around the camera, finest near it, its
// waves worked out from the wind, over everything else drawn in the scene's rendering pass.
class WaterRenderer {
 public:
  static constexpr std::uint32_t kFramesInFlight = 2;

  struct Target {
    VkFormat color;
    VkFormat depth;
    VkSampleCountFlagBits samples;
  };
  // `frameLayout` is the scene's frame data, which the water reads too.
  WaterRenderer(Gpu& gpu, VkDescriptorSetLayout frameLayout, Target target);
  ~WaterRenderer();
  WaterRenderer(const WaterRenderer&) = delete;
  WaterRenderer& operator=(const WaterRenderer&) = delete;

  // Whether the GPU can draw it: water blends with two outputs, which nearly every desktop GPU can.
  bool available() const { return pipeline_ != VK_NULL_HANDLE; }

  // Records this frame's water data, and any new height map's copy to the GPU, before the
  // rendering pass. `retire` frees what it no longer needs once no frame in flight uses it.
  void prepare(VkCommandBuffer commands, std::uint32_t frame, const Water& water, glm::vec3 camera,
               const std::function<void(GpuBuffer)>& retire);
  // Records drawing it, inside the scene's rendering pass. Returns its triangles.
  std::uint64_t draw(VkCommandBuffer commands, std::uint32_t frame, VkDescriptorSet frameSet);

  void reloadShader(std::span<const std::uint32_t> spirv);
  // Draws into pictures of this many samples a pixel from now on.
  void setSamples(VkSampleCountFlagBits samples);

 private:
  void createPipeline(std::span<const std::uint32_t> spirv);
  void setHeightMap(std::uint32_t frame, VkImageView view);

  Gpu& gpu_;
  Target target_;
  VkDescriptorSetLayout frameLayout_;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kFramesInFlight> sets_{};
  std::array<GpuBuffer, kFramesInFlight> data_;
  std::array<VkImageView, kFramesInFlight> bound_{};  // the height map each frame's set points at
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  VkSampler sampler_ = VK_NULL_HANDLE;
  GpuBuffer vertices_, indices_;
  std::uint32_t indexCount_ = 0;

  // The ground's heights on the GPU: the scene's, or none, deep everywhere.
  std::weak_ptr<const HeightMap> heightMap_;
  const HeightMap* heightMapAddress_ = nullptr;
  GpuImage heights_;
  GpuImage none_;
  bool hasHeights_ = false;
  std::vector<GpuImage> oldHeights_;  // freed with the renderer, which rarely sees more than one
};

}  // namespace archipelago::render
