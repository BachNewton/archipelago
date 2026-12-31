#include "render/gpu.hpp"

#include <archipelago/core/log.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace archipelago::render {
namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL onValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                   VkDebugUtilsMessageTypeFlagsEXT type,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
  // General warnings come from the Vulkan loader, mostly about overlays other apps install.
  bool isError = severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  if (!isError && !(type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT)) return VK_FALSE;
  if (isError) {
    ++*static_cast<std::atomic<std::uint32_t>*>(user);
    log::error("Vulkan: {}", data->pMessage);
  } else {
    log::warn("Vulkan: {}", data->pMessage);
  }
  return VK_FALSE;
}

bool layerAvailable(const char* name) {
  std::uint32_t count = 0;
  vkEnumerateInstanceLayerProperties(&count, nullptr);
  std::vector<VkLayerProperties> layers(count);
  vkEnumerateInstanceLayerProperties(&count, layers.data());
  return std::ranges::any_of(layers, [&](const VkLayerProperties& layer) { return std::strcmp(layer.layerName, name) == 0; });
}

// Development builds know where vcpkg put the validation layer, so it works without the Vulkan SDK.
void addDevelopmentLayerPath() {
#ifdef ARCHIPELAGO_VALIDATION_LAYER_DIR
  if (std::getenv("VK_ADD_LAYER_PATH")) return;
#ifdef _WIN32
  _putenv_s("VK_ADD_LAYER_PATH", ARCHIPELAGO_VALIDATION_LAYER_DIR);
#else
  setenv("VK_ADD_LAYER_PATH", ARCHIPELAGO_VALIDATION_LAYER_DIR, 1);
#endif
#endif
}

bool hasDeviceExtension(VkPhysicalDevice device, const char* name) {
  std::uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> extensions(count);
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
  return std::ranges::any_of(extensions, [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
}

std::string lowercase(std::string text) {
  std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

int typeScore(VkPhysicalDeviceType type) {
  switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 4;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 1;
    default: return 0;
  }
}

}  // namespace

Gpu::Gpu(const GpuOptions& options) : options_(options) {
  if (volkInitialize() != VK_SUCCESS) {
    throw std::runtime_error("Vulkan isn't available on this computer. Updating the graphics driver usually fixes this.");
  }
  if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
    throw std::runtime_error("This computer's Vulkan is older than 1.3. Updating the graphics driver usually fixes this.");
  }

  std::vector<const char*> layers;
  std::vector<const char*> extensions = options.instanceExtensions;
  if (options.validation) {
    addDevelopmentLayerPath();
    if (layerAvailable(kValidationLayer)) {
      layers.push_back(kValidationLayer);
      extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
      validating_ = true;
    } else {
      log::warn("Vulkan's validation layer wasn't found, so rendering runs unchecked.");
    }
  }

  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "archipelago";
  app.pEngineName = "archipelago";
  app.apiVersion = VK_API_VERSION_1_3;

  VkDebugUtilsMessengerCreateInfoEXT messenger{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
  messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
  messenger.pfnUserCallback = onValidationMessage;
  messenger.pUserData = &validationErrors_;

  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pNext = validating_ ? &messenger : nullptr;
  info.pApplicationInfo = &app;
  info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
  info.ppEnabledLayerNames = layers.data();
  info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
  info.ppEnabledExtensionNames = extensions.data();
  check(vkCreateInstance(&info, nullptr, &instance_), "Creating the Vulkan instance");
  volkLoadInstance(instance_);

  if (validating_) check(vkCreateDebugUtilsMessengerEXT(instance_, &messenger, nullptr, &messenger_), "Starting validation");
}

Gpu::~Gpu() {
  if (device_) {
    vkDeviceWaitIdle(device_);
    vkDestroyCommandPool(device_, commandPool_, nullptr);
    vmaDestroyAllocator(allocator_);
    vkDestroyDevice(device_, nullptr);
  }
  if (messenger_) vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
  if (instance_) vkDestroyInstance(instance_, nullptr);
}

void Gpu::createDevice(VkSurfaceKHR surface) {
  std::uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance_, &count, nullptr);
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(instance_, &count, devices.data());

  int bestScore = -1;
  std::vector<std::string> seen;
  std::string preferred = lowercase(options_.preferredGpu);
  for (VkPhysicalDevice device : devices) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(device, &properties);
    seen.emplace_back(properties.deviceName);
    if (properties.apiVersion < VK_API_VERSION_1_3) continue;
    if (!preferred.empty() && lowercase(properties.deviceName).find(preferred) == std::string::npos) continue;

    VkPhysicalDeviceVulkan13Features features13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &features13};
    vkGetPhysicalDeviceFeatures2(device, &features);
    if (!features13.dynamicRendering || !features13.synchronization2) continue;
    if (surface && !hasDeviceExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;

    std::uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, families.data());
    int family = -1;
    for (std::uint32_t i = 0; i < familyCount && family < 0; ++i) {
      if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
      VkBool32 presents = VK_TRUE;
      if (surface) vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presents);
      if (presents) family = static_cast<int>(i);
    }
    if (family < 0) continue;

    int score = typeScore(properties.deviceType);
    if (score > bestScore) {
      bestScore = score;
      physicalDevice_ = device;
      queueFamily_ = static_cast<std::uint32_t>(family);
      name_ = properties.deviceName;
    }
  }

  if (!physicalDevice_) {
    std::string list;
    for (const std::string& name : seen) list += "\n  " + name;
    if (list.empty()) list = " none";
    throw std::runtime_error(std::format("No GPU here supports what the app needs (Vulkan 1.3{}). GPUs found:{}",
                                         preferred.empty() ? "" : ", named like '" + options_.preferredGpu + "'", list));
  }
  log::info("GPU: {}", name_);

  VkPhysicalDeviceIDProperties ids{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &ids};
  vkGetPhysicalDeviceProperties2(physicalDevice_, &properties);
  vendorId_ = properties.properties.vendorID;
  if (ids.deviceLUIDValid) {
    std::array<std::uint8_t, 8> luid;
    std::memcpy(luid.data(), ids.deviceLUID, luid.size());
    luid_ = luid;
  }

  float priority = 1.0f;
  VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queueInfo.queueFamilyIndex = queueFamily_;
  queueInfo.queueCount = 1;
  queueInfo.pQueuePriorities = &priority;

  VkPhysicalDeviceVulkan13Features enable13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  enable13.dynamicRendering = VK_TRUE;
  enable13.synchronization2 = VK_TRUE;
  VkPhysicalDeviceFeatures2 enable{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &enable13};
  VkPhysicalDeviceFeatures available;
  vkGetPhysicalDeviceFeatures(physicalDevice_, &available);
  if (available.samplerAnisotropy) {
    enable.features.samplerAnisotropy = VK_TRUE;
    anisotropy_ = std::min(8.0f, properties.properties.limits.maxSamplerAnisotropy);
  }
  if (available.dualSrcBlend) {
    enable.features.dualSrcBlend = VK_TRUE;
    dualSourceBlending_ = true;
  }
  if (available.fillModeNonSolid) {
    enable.features.fillModeNonSolid = VK_TRUE;
    wireframe_ = true;
  }
  if (available.pipelineStatisticsQuery) {
    enable.features.pipelineStatisticsQuery = VK_TRUE;
    countsShaderRuns_ = true;
  }

  std::vector<const char*> extensions;
  if (surface) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  info.pNext = &enable;
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &queueInfo;
  info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
  info.ppEnabledExtensionNames = extensions.data();
  check(vkCreateDevice(physicalDevice_, &info, nullptr, &device_), "Creating the GPU device");
  volkLoadDevice(device_);
  vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);

  VmaVulkanFunctions functions{};
  functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
  functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
  VmaAllocatorCreateInfo allocatorInfo{};
  allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
  allocatorInfo.instance = instance_;
  allocatorInfo.physicalDevice = physicalDevice_;
  allocatorInfo.device = device_;
  allocatorInfo.pVulkanFunctions = &functions;
  check(vmaCreateAllocator(&allocatorInfo, &allocator_), "Creating the GPU memory allocator");

  VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  poolInfo.queueFamilyIndex = queueFamily_;
  check(vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_), "Creating a command pool");
}

void Gpu::submitAndWait(const std::function<void(VkCommandBuffer)>& record) {
  VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocateInfo.commandPool = commandPool_;
  allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  allocateInfo.commandBufferCount = 1;
  VkCommandBuffer commands;
  check(vkAllocateCommandBuffers(device_, &allocateInfo, &commands), "Allocating a command buffer");

  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(commands, &begin), "Recording commands");
  record(commands);
  check(vkEndCommandBuffer(commands), "Recording commands");

  VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  check(vkCreateFence(device_, &fenceInfo, nullptr, &fence), "Creating a fence");
  VkCommandBufferSubmitInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  commandInfo.commandBuffer = commands;
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &commandInfo;
  check(vkQueueSubmit2(queue_, 1, &submit, fence), "Submitting work to the GPU");
  check(vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX), "Waiting for the GPU");
  vkDestroyFence(device_, fence, nullptr);
  vkFreeCommandBuffers(device_, commandPool_, 1, &commands);
}

}  // namespace archipelago::render
