#pragma once

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <RmlUi/Core/RenderInterface.h>

#include <cstdint>
#include <map>
#include <string>
#include <span>
#include <vector>

namespace archipelago::ui {

// Draws RmlUi's interface with Vulkan, into the rendering pass the Renderer opens for overlays.
class UiRenderer final : public Rml::RenderInterface {
 public:
  UiRenderer(render::Gpu& gpu, VkFormat colorFormat);
  ~UiRenderer() override;
  UiRenderer(const UiRenderer&) = delete;
  UiRenderer& operator=(const UiRenderer&) = delete;

  // Bracket RmlUi's drawing for one frame. `frameNumber` counts frames, so resources RmlUi
  // releases are kept until the GPU has finished every frame that might still use them.
  void begin(VkCommandBuffer commands, VkExtent2D size, std::uint64_t frameNumber);
  void end();

  // Replaces the UI shader with a recompiled one. Waits for the GPU to be idle.
  void reloadShader(std::span<const std::uint32_t> spirv);

  // A PNG that documents can show by name (see Interface::addImage).
  void addImage(std::string name, std::span<const unsigned char> png) { images_[std::move(name)] = png; }

  Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
  void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override;
  void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
  Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override;
  Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override;
  void ReleaseTexture(Rml::TextureHandle texture) override;
  void EnableScissorRegion(bool enable) override;
  void SetScissorRegion(Rml::Rectanglei region) override;

 private:
  struct Geometry {
    render::GpuBuffer vertices;
    render::GpuBuffer indices;
    std::uint32_t indexCount = 0;
  };
  struct Texture {
    render::GpuImage image;
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
  };
  struct Retired {
    std::uint64_t frame;
    Geometry* geometry = nullptr;
    Texture* texture = nullptr;
  };

  void createPipeline(std::span<const std::uint32_t> spirv);
  Texture* createTexture(const Rml::byte* rgba, std::uint32_t width, std::uint32_t height, VkFormat format = VK_FORMAT_R8G8B8A8_UNORM);
  void destroy(Geometry* geometry);
  void destroy(Texture* texture);
  void releaseFinished();

  render::Gpu& gpu_;
  VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
  VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
  VkSampler sampler_ = VK_NULL_HANDLE;
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  VkFormat colorFormat_;
  Texture* white_ = nullptr;  // for untextured geometry

  VkCommandBuffer commands_ = VK_NULL_HANDLE;
  VkExtent2D size_{0, 0};
  std::uint64_t frame_ = 0;
  bool scissorEnabled_ = false;
  VkRect2D scissor_{};
  std::vector<Retired> retired_;
  std::map<std::string, std::span<const unsigned char>, std::less<>> images_;
};

}  // namespace archipelago::ui
