#pragma once

// Every engine file that touches Vulkan includes this rather than Vulkan's own headers: volk
// loads Vulkan at runtime, so the app starts and explains itself on machines without it.
#include <volk.h>

#include <vk_mem_alloc.h>

#include <format>
#include <stdexcept>

namespace archipelago::render {

inline void check(VkResult result, const char* what) {
  if (result != VK_SUCCESS) throw std::runtime_error(std::format("{} failed (Vulkan error {})", what, static_cast<int>(result)));
}

}  // namespace archipelago::render
