// The Vulkan Memory Allocator's implementation, built once for the whole engine. It finds
// Vulkan's functions through volk rather than linking them.
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include "render/vulkan.hpp"
