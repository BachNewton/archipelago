#pragma once

#include <archipelago/render/scene.hpp>

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace archipelago::render {

struct Pixels {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> rgba;  // sRGB, row by row from the top
};

// Draws a Scene into an image of its own. A window then copies that image to the screen, and
// a headless run copies it back to memory, so both see exactly the same picture.
class Renderer {
 public:
  static constexpr std::uint32_t kFramesInFlight = 2;

  // A scene renderer draws the 3D scene; an interface-only one just clears to the scene's sky
  // color, for an app that's only UI, and sets up nothing for 3D.
  enum class Mode { Scene, InterfaceOnly };

  Renderer(Gpu& gpu, VkFormat colorFormat, VkExtent2D size, Mode mode = Mode::Scene);
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  VkExtent2D size() const { return size_; }
  void resize(VkExtent2D size);

  // Draws over the finished 3D picture, such as the UI. It records into a rendering pass on the
  // picture itself, with the viewport and scissor covering it.
  using Overlay = std::function<void(VkCommandBuffer)>;

  // Records drawing `scene`, then `overlay` if given. Afterwards image() holds the picture, ready
  // to be copied from (VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL). `frame` picks this frame's share of
  // per-frame data.
  void record(VkCommandBuffer commands, std::uint32_t frame, const Scene& scene, const Overlay& overlay = {});
  VkImage image() const { return resolved_.image; }

  // Replaces the lit shader with a recompiled one. Waits for the GPU to be idle.
  void reloadShader(std::span<const std::uint32_t> spirv);

  // Draws `scene` and reads the picture back.
  Pixels capture(const Scene& scene, const Overlay& overlay = {});
  // Draws `scene` and waits for the GPU to finish, without reading the picture back.
  void drawAndWait(const Scene& scene, const Overlay& overlay = {});

 private:
  void createTargets();
  void destroyTargets();
  void createPipeline(std::span<const std::uint32_t> spirv);

  void recordInterfaceOnly(VkCommandBuffer commands, const Scene& scene, const Overlay& overlay);

  Gpu& gpu_;
  Mode mode_;
  VkFormat colorFormat_;
  VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
  VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
  VkExtent2D size_;

  GpuImage multisampled_;  // drawn into when multisampling, then averaged into resolved_
  GpuImage resolved_;
  GpuImage depth_;

  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  GpuBuffer cubeVertices_;
  GpuBuffer cubeIndices_;
  std::array<GpuBuffer, kFramesInFlight> instances_;
};

}  // namespace archipelago::render
