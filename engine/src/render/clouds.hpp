#pragma once

#include <archipelago/render/scene.hpp>

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <span>

namespace archipelago::render {

// Draws a scene's clouds (see clouds.slang), after everything else in the scene: each sight line is
// followed through the cloud layer into a picture smaller than the scene's, stopping at whatever
// the scene drew, and that picture is laid over the scene's. The noise the clouds are shaped from
// is worked out on the GPU in the first frame that has clouds. Each frame also draws where the
// clouds' shadows fall, seen from above, over a square of ground around the camera.
class CloudRenderer {
 public:
  static constexpr std::uint32_t kFramesInFlight = 2;

  // `frameLayout` is the scene's frame data, which the clouds read too; `sceneFormat` the format
  // of the scene's picture, which they're laid over.
  CloudRenderer(Gpu& gpu, VkDescriptorSetLayout frameLayout, VkFormat sceneFormat);
  ~CloudRenderer();
  CloudRenderer(const CloudRenderer&) = delete;
  CloudRenderer& operator=(const CloudRenderer&) = delete;

  // What a frame's clouds are drawn from: the scene's depth, in the shader-read layout, its size
  // and its camera; the direction toward the sun; and how to free a picture once no frame in
  // flight uses it.
  struct Frame {
    std::uint32_t index;
    VkDescriptorSet frameSet;
    VkImageView depth;
    VkExtent2D size;
    float verticalFov;  // the camera's, in radians
    glm::vec3 camera;   // where it is
    glm::vec3 toSun;
    std::function<void(GpuImage)> retire;
    // Called as the work a call records begins and as it ends, to count it.
    std::function<void()> begun, ending;
  };
  // Where a frame's shadow picture lies: its square's middle, in x and z; 1 over the square's width
  // in meters; the direction its shadows are cast from, toward the sun but never lower than the
  // picture can follow; and how distinct they are, 0 with the sun too low, when the picture's
  // average stands in for them.
  struct ShadePlacement {
    glm::vec2 middle;
    float perMeter;
    glm::vec3 sunward;
    float distinct;
  };
  static ShadePlacement shadePlacement(const Clouds& clouds, glm::vec3 camera, glm::vec3 toSun);
  // Records drawing the frame's shadow picture, outside any rendering pass and before anything
  // reads it: the scene's pass, when clouds shade the scene, and march(). The first of a frame's
  // calls.
  void shade(VkCommandBuffer commands, const Clouds& clouds, const Frame& frame);
  // The shadow picture, for the scene's shaders to read once shade() has recorded it.
  VkDescriptorImageInfo shadePicture() const { return {shadeSampler_, shade_.image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; }
  // Records following the sight lines through the clouds, outside any rendering pass.
  void march(VkCommandBuffer commands, const Frame& frame);
  // Records laying them over the scene, inside a rendering pass on its picture, after march().
  void blend(VkCommandBuffer commands, const Frame& frame);

  void reloadShader(std::span<const std::uint32_t> spirv);

  // The size in bytes of the pictures a frame's clouds are drawn into, for counting its work: the
  // cloud picture and the shadow picture.
  std::uint64_t pictureBytes() const;

 private:
  // Matches CloudSettings in clouds.slang.
  struct Settings {
    glm::vec4 layer;
    glm::vec4 drift;
    glm::vec4 march;
    glm::vec4 picture;
    glm::vec4 shade;
    glm::vec4 shadeSun;
  };
  // A box or a square on the GPU with its smaller averaged copies, and its full size alone, for
  // writing: the noise, and the shadow picture.
  struct Noise {
    GpuImage image;
    VkImageView store = VK_NULL_HANDLE;
    std::uint32_t size = 0;
    std::uint32_t levels = 1;
    bool flat = false;  // a square rather than a box
  };

  Noise createNoise(std::uint32_t size, bool flat, VkFormat format, VkImageUsageFlags usage, bool smaller);
  void destroyNoise(Noise& noise);
  void recordShade(VkCommandBuffer commands);
  void recordNoise(VkCommandBuffer commands);
  void createPipelines(std::span<const std::uint32_t> spirv);
  void destroyPipelines();

  Gpu& gpu_;
  VkFormat sceneFormat_;
  Noise shape_, detail_, weather_, shade_;
  bool noiseMade_ = false;
  Clouds::Noise noiseKind_ = Clouds::Noise::Cellular;  // the noise the boxes hold
  GpuImage picture_;
  VkExtent2D pictureSize_{0, 0};
  Settings settings_{};
  VkSampler noiseSampler_ = VK_NULL_HANDLE, depthSampler_ = VK_NULL_HANDLE, pictureSampler_ = VK_NULL_HANDLE, shadeSampler_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kFramesInFlight> sets_{};
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline marchPipeline_ = VK_NULL_HANDLE, blendPipeline_ = VK_NULL_HANDLE, shadePipeline_ = VK_NULL_HANDLE;
  VkPipeline shapePipeline_ = VK_NULL_HANDLE, detailPipeline_ = VK_NULL_HANDLE, weatherPipeline_ = VK_NULL_HANDLE;
};

}  // namespace archipelago::render
