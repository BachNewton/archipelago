#pragma once

#include "render/vulkan.hpp"

#include <array>
#include <atomic>
#include <optional>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace archipelago::render {

struct GpuOptions {
  std::vector<const char*> instanceExtensions;  // what the window needs; empty without one
  bool validation = false;
  std::string preferredGpu;  // part of a GPU's name; empty chooses the most capable
};

// The Vulkan instance, the chosen GPU and its device: everything else in rendering hangs off this.
class Gpu {
 public:
  explicit Gpu(const GpuOptions& options);
  ~Gpu();
  Gpu(const Gpu&) = delete;
  Gpu& operator=(const Gpu&) = delete;

  // Chooses a GPU and creates its device. With a surface, the GPU must be able to show images on it.
  void createDevice(VkSurfaceKHR surface);

  VkInstance instance() const { return instance_; }
  VkPhysicalDevice physicalDevice() const { return physicalDevice_; }
  VkDevice device() const { return device_; }
  VkQueue queue() const { return queue_; }
  std::uint32_t queueFamily() const { return queueFamily_; }
  VmaAllocator allocator() const { return allocator_; }
  const std::string& name() const { return name_; }
  std::uint32_t vendorId() const { return vendorId_; }
  // Windows' identifier for the GPU's adapter, when the driver reports it (8 bytes).
  const std::optional<std::array<std::uint8_t, 8>>& luid() const { return luid_; }
  bool validating() const { return validating_; }
  // How much textures seen at a slant are sharpened (anisotropic filtering); 1 when the GPU can't.
  float anisotropy() const { return anisotropy_; }
  // Whether the GPU can count how often each shader runs (pipeline statistics queries).
  // Whether a fragment shader can give blending two outputs, as water uses.
  bool dualSourceBlending() const { return dualSourceBlending_; }
  // Whether it can draw only the edges of triangles.
  bool wireframe() const { return wireframe_; }
  bool countsShaderRuns() const { return countsShaderRuns_; }
  std::uint32_t validationErrors() const { return validationErrors_.load(); }

  // Records commands with `record`, runs them and waits for them to finish.
  void submitAndWait(const std::function<void(VkCommandBuffer)>& record);

 private:
  GpuOptions options_;
  VkInstance instance_ = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
  VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  std::uint32_t queueFamily_ = 0;
  VmaAllocator allocator_ = nullptr;
  VkCommandPool commandPool_ = VK_NULL_HANDLE;
  std::string name_;
  std::uint32_t vendorId_ = 0;
  std::optional<std::array<std::uint8_t, 8>> luid_;
  bool validating_ = false;
  float anisotropy_ = 1.0f;
  bool countsShaderRuns_ = false;
  bool dualSourceBlending_ = false;
  bool wireframe_ = false;
  std::atomic<std::uint32_t> validationErrors_{0};
};

}  // namespace archipelago::render
