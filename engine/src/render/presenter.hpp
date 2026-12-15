#pragma once

#include "render/gpu.hpp"
#include "render/renderer.hpp"

#include <array>
#include <optional>
#include <vector>

namespace archipelago::render {

// Shows the Renderer's pictures in a window: owns the swapchain and the per-frame
// synchronization, and keeps both sized to the window.
class Presenter {
 public:
  Presenter(Gpu& gpu, VkSurfaceKHR surface, VkExtent2D windowPixels);
  ~Presenter();
  Presenter(const Presenter&) = delete;
  Presenter& operator=(const Presenter&) = delete;

  VkFormat format() const { return format_; }
  VkExtent2D extent() const { return extent_; }

  // Draws one frame and shows it. Skips the frame while the window has no area. Returns whether the
  // window shows the frame as drawn: not when it was skipped, or the window changed under it.
  bool present(Renderer& renderer, const Scene& scene, VkExtent2D windowPixels, const Renderer::Overlay& overlay = {});

  // Whether frames wait for the display's refresh. Without the limit the frame rate shows what
  // the app could reach, at the cost of tearing.
  void setLimitToDisplay(bool limit);
  // How long the GPU spent on the most recent frame it has finished, if this GPU can tell.
  std::optional<float> gpuMilliseconds() const { return gpuMilliseconds_; }

  // Where the most recent present() spent its time on the CPU, in milliseconds.
  struct Timings {
    float waitingForGpu = 0.0f;  // for the frame that last used this frame's resources
    float acquiring = 0.0f;      // a window image to draw into
    float recording = 0.0f;
    float submitting = 0.0f;
    float presenting = 0.0f;
  };
  const Timings& timings() const { return timings_; }

 private:
  struct Frame {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    VkSemaphore imageAcquired = VK_NULL_HANDLE;
  };

  void rebuild(VkExtent2D windowPixels);

  Gpu& gpu_;
  VkSurfaceKHR surface_;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkColorSpaceKHR colorSpace_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  VkExtent2D extent_{0, 0};
  std::vector<VkImage> images_;
  std::vector<VkSemaphore> imageRendered_;  // one per swapchain image
  std::array<Frame, Renderer::kFramesInFlight> frames_;
  std::uint32_t frame_ = 0;
  bool stale_ = false;
  bool limitToDisplay_ = true;
  std::vector<VkPresentModeKHR> presentModes_;

  // Two timestamps per frame in flight: when its work started and ended on the GPU.
  VkQueryPool timestamps_ = VK_NULL_HANDLE;
  float nanosecondsPerTick_ = 0.0f;
  std::uint64_t timestampMask_ = 0;
  std::array<bool, Renderer::kFramesInFlight> timed_{};
  std::optional<float> gpuMilliseconds_;
  Timings timings_;
};

}  // namespace archipelago::render
