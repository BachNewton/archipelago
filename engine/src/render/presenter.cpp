#include "render/presenter.hpp"

#include <archipelago/core/log.hpp>

#include <algorithm>
#include <chrono>

namespace archipelago::render {
namespace {

void presentBarrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
             VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
  VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  b.srcStageMask = srcStage;
  b.srcAccessMask = srcAccess;
  b.dstStageMask = dstStage;
  b.dstAccessMask = dstAccess;
  b.oldLayout = from;
  b.newLayout = to;
  b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = image;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &b;
  vkCmdPipelineBarrier2(commands, &dependency);
}

}  // namespace

Presenter::Presenter(Gpu& gpu, VkSurfaceKHR surface, VkExtent2D windowPixels) : gpu_(gpu), surface_(surface) {
  VkDevice device = gpu_.device();

  std::uint32_t count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_.physicalDevice(), surface_, &count, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_.physicalDevice(), surface_, &count, formats.data());
  if (formats.empty()) throw std::runtime_error("The window offers no image formats to draw in.");
  // An sRGB format, so the shaders' linear colors show correctly.
  auto chosen = std::ranges::find_if(formats, [](const VkSurfaceFormatKHR& f) {
    return (f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
           f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  });
  const VkSurfaceFormatKHR& surfaceFormat = chosen != formats.end() ? *chosen : formats.front();
  format_ = surfaceFormat.format;
  colorSpace_ = surfaceFormat.colorSpace;

  std::uint32_t modeCount = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(gpu_.physicalDevice(), surface_, &modeCount, nullptr);
  presentModes_.resize(modeCount);
  vkGetPhysicalDeviceSurfacePresentModesKHR(gpu_.physicalDevice(), surface_, &modeCount, presentModes_.data());

  std::uint32_t familyCount = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu_.physicalDevice(), &familyCount, nullptr);
  std::vector<VkQueueFamilyProperties> families(familyCount);
  vkGetPhysicalDeviceQueueFamilyProperties(gpu_.physicalDevice(), &familyCount, families.data());
  std::uint32_t validBits = families[gpu_.queueFamily()].timestampValidBits;
  if (validBits > 0) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(gpu_.physicalDevice(), &properties);
    nanosecondsPerTick_ = properties.limits.timestampPeriod;
    timestampMask_ = validBits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << validBits) - 1;
    VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = 2 * Renderer::kFramesInFlight;
    check(vkCreateQueryPool(device, &queryInfo, nullptr, &timestamps_), "Creating GPU timers");
  }

  for (Frame& frame : frames_) {
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = gpu_.queueFamily();
    check(vkCreateCommandPool(device, &poolInfo, nullptr, &frame.pool), "Creating a command pool");
    VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = frame.pool;
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device, &allocateInfo, &frame.commands), "Allocating a command buffer");
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    check(vkCreateFence(device, &fenceInfo, nullptr, &frame.done), "Creating a fence");
    VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &frame.imageAcquired), "Creating a semaphore");
  }

  rebuild(windowPixels);
}

Presenter::~Presenter() {
  VkDevice device = gpu_.device();
  vkDeviceWaitIdle(device);
  for (Frame& frame : frames_) {
    vkDestroySemaphore(device, frame.imageAcquired, nullptr);
    vkDestroyFence(device, frame.done, nullptr);
    vkDestroyCommandPool(device, frame.pool, nullptr);
  }
  for (VkSemaphore semaphore : imageRendered_) vkDestroySemaphore(device, semaphore, nullptr);
  if (swapchain_) vkDestroySwapchainKHR(device, swapchain_, nullptr);
  if (timestamps_) vkDestroyQueryPool(device, timestamps_, nullptr);
}

void Presenter::setLimitToDisplay(bool limit) {
  if (limit == limitToDisplay_) return;
  limitToDisplay_ = limit;
  stale_ = true;
}

void Presenter::rebuild(VkExtent2D windowPixels) {
  VkDevice device = gpu_.device();
  vkDeviceWaitIdle(device);
  stale_ = false;

  VkSurfaceCapabilitiesKHR capabilities;
  check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu_.physicalDevice(), surface_, &capabilities), "Reading the window's capabilities");
  if (capabilities.currentExtent.width != UINT32_MAX) {
    extent_ = capabilities.currentExtent;
  } else {
    extent_.width = std::clamp(windowPixels.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
    extent_.height = std::clamp(windowPixels.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
  }
  if (extent_.width == 0 || extent_.height == 0) return;  // minimized: rebuild once it has an area again
  if (!(capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
    throw std::runtime_error("The window can't receive copied images.");
  }

  std::uint32_t imageCount = capabilities.minImageCount + 1;
  if (capabilities.maxImageCount > 0) imageCount = std::min(imageCount, capabilities.maxImageCount);

  VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!(capabilities.supportedCompositeAlpha & compositeAlpha)) {
    for (VkCompositeAlphaFlagBitsKHR option : {VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                               VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR}) {
      if (capabilities.supportedCompositeAlpha & option) {
        compositeAlpha = option;
        break;
      }
    }
  }

  VkSwapchainKHR old = swapchain_;
  VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  info.surface = surface_;
  info.minImageCount = imageCount;
  info.imageFormat = format_;
  info.imageColorSpace = colorSpace_;
  info.imageExtent = extent_;
  info.imageArrayLayers = 1;
  info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  info.preTransform = capabilities.currentTransform;
  info.compositeAlpha = compositeAlpha;
  // FIFO keeps in step with the display and is available everywhere. Unlimited, IMMEDIATE shows
  // each frame as soon as it's done; MAILBOX, where that's missing, drops frames instead of tearing.
  info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  if (!limitToDisplay_) {
    for (VkPresentModeKHR mode : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR}) {
      if (std::ranges::find(presentModes_, mode) != presentModes_.end()) {
        info.presentMode = mode;
        break;
      }
    }
  }
  info.clipped = VK_TRUE;
  info.oldSwapchain = old;
  check(vkCreateSwapchainKHR(device, &info, nullptr, &swapchain_), "Creating the swapchain");
  log::info("Swapchain: {}x{}, {} images, {}", extent_.width, extent_.height, imageCount,
            info.presentMode == VK_PRESENT_MODE_FIFO_KHR ? "in step with the display (FIFO)"
            : info.presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : "mailbox");
  if (old) vkDestroySwapchainKHR(device, old, nullptr);

  std::uint32_t count = 0;
  vkGetSwapchainImagesKHR(device, swapchain_, &count, nullptr);
  images_.resize(count);
  vkGetSwapchainImagesKHR(device, swapchain_, &count, images_.data());

  for (VkSemaphore semaphore : imageRendered_) vkDestroySemaphore(device, semaphore, nullptr);
  imageRendered_.resize(count);
  for (VkSemaphore& semaphore : imageRendered_) {
    VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore), "Creating a semaphore");
  }
}

bool Presenter::present(Renderer& renderer, const Scene& scene, VkExtent2D windowPixels, const Renderer::Overlay& overlay) {
  if (stale_ || windowPixels.width != extent_.width || windowPixels.height != extent_.height || !swapchain_) {
    rebuild(windowPixels);
  }
  if (extent_.width == 0 || extent_.height == 0 || !swapchain_) return false;
  renderer.resize(extent_);

  using Clock = std::chrono::steady_clock;
  auto mark = Clock::now();
  auto since = [&mark] {
    auto now = Clock::now();
    float milliseconds = std::chrono::duration<float, std::milli>(now - mark).count();
    mark = now;
    return milliseconds;
  };
  timings_ = {};

  VkDevice device = gpu_.device();
  Frame& frame = frames_[frame_];
  check(vkWaitForFences(device, 1, &frame.done, VK_TRUE, UINT64_MAX), "Waiting for the GPU");
  timings_.waitingForGpu = since();
  if (timestamps_ && timed_[frame_]) {
    std::uint64_t ticks[2];
    if (vkGetQueryPoolResults(device, timestamps_, frame_ * 2, 2, sizeof(ticks), ticks, sizeof(std::uint64_t),
                              VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
      std::uint64_t elapsed = ((ticks[1] & timestampMask_) - (ticks[0] & timestampMask_)) & timestampMask_;
      gpuMilliseconds_ = static_cast<float>(static_cast<double>(elapsed) * nanosecondsPerTick_ / 1e6);
    }
  }

  std::uint32_t index = 0;
  VkResult acquired = vkAcquireNextImageKHR(device, swapchain_, UINT64_MAX, frame.imageAcquired, VK_NULL_HANDLE, &index);
  if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
    stale_ = true;
    return false;
  }
  timings_.acquiring = since();
  if (acquired != VK_SUBOPTIMAL_KHR) check(acquired, "Getting a window image");
  check(vkResetFences(device, 1, &frame.done), "Resetting a fence");

  check(vkResetCommandPool(device, frame.pool, 0), "Resetting a command pool");
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(frame.commands, &begin), "Recording commands");

  if (timestamps_) {
    vkCmdResetQueryPool(frame.commands, timestamps_, frame_ * 2, 2);
    vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestamps_, frame_ * 2);
  }
  renderer.record(frame.commands, frame_, scene, overlay);

  VkImage target = images_[index];
  presentBarrier(frame.commands, target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
          VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
  VkImageCopy region{};
  region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.extent = {extent_.width, extent_.height, 1};
  vkCmdCopyImage(frame.commands, renderer.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                 &region);
  presentBarrier(frame.commands, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
  if (timestamps_) {
    vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamps_, frame_ * 2 + 1);
    timed_[frame_] = true;
  }
  check(vkEndCommandBuffer(frame.commands), "Recording commands");

  timings_.recording = since();
  VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  wait.semaphore = frame.imageAcquired;
  wait.stageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
  VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  signal.semaphore = imageRendered_[index];
  signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkCommandBufferSubmitInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  commandInfo.commandBuffer = frame.commands;
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  submit.waitSemaphoreInfoCount = 1;
  submit.pWaitSemaphoreInfos = &wait;
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &commandInfo;
  submit.signalSemaphoreInfoCount = 1;
  submit.pSignalSemaphoreInfos = &signal;
  check(vkQueueSubmit2(gpu_.queue(), 1, &submit, frame.done), "Submitting a frame");
  timings_.submitting = since();

  VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  presentInfo.waitSemaphoreCount = 1;
  presentInfo.pWaitSemaphores = &imageRendered_[index];
  presentInfo.swapchainCount = 1;
  presentInfo.pSwapchains = &swapchain_;
  presentInfo.pImageIndices = &index;
  VkResult presented = vkQueuePresentKHR(gpu_.queue(), &presentInfo);
  timings_.presenting = since();
  if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
    stale_ = true;
  } else {
    check(presented, "Showing a frame");
  }

  frame_ = (frame_ + 1) % Renderer::kFramesInFlight;
  return !stale_;
}

}  // namespace archipelago::render
