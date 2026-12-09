#include "render/atmosphere.hpp"

#include "render/shader_code.hpp"

#include <cstring>

namespace archipelago::render {
namespace {

constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkExtent2D kTransmittanceSize{512, 128};
constexpr VkExtent2D kMultipleSize{32, 32};
constexpr VkExtent2D kSkyViewSize{384, 216};

// Matches Lighting in air.slang.
struct Lighting {
  glm::vec4 exposure{1.0f, 1.0f, 1.0f, 0.0f};
  glm::vec4 sun{0.0f}, skyAbove{0.0f}, skyBelow{0.0f};
};

std::uint32_t groups(std::uint32_t size) { return (size + 7) / 8; }

}  // namespace

Atmosphere::Atmosphere(Gpu& gpu) : gpu_(gpu) {
  VkDevice device = gpu_.device();
  constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  transmittance_ = createImage(gpu_, kFormat, kTransmittanceSize, VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_COLOR_BIT);
  multiple_ = createImage(gpu_, kFormat, kMultipleSize, VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_COLOR_BIT);
  skyViewRough_ = createImage(gpu_, kFormat, kSkyViewSize, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
  skyView_ = createImage(gpu_, kFormat, kSkyViewSize, VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_COLOR_BIT);

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  // Across, the sky-view picture goes all the way round; everything else stops at its edges.
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_), "Creating the atmosphere's sampler");

  lighting_ = createBuffer(gpu_, sizeof(Lighting), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
  Lighting initial;
  std::memcpy(lighting_.mapped, &initial, sizeof(initial));
  vmaFlushAllocation(gpu_.allocator(), lighting_.allocation, 0, VK_WHOLE_SIZE);

  VkDescriptorSetLayoutBinding bindings[8];
  for (std::uint32_t i = 0; i < 3; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  for (std::uint32_t i = 3; i < 6; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  bindings[6] = {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  bindings[7] = {7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 8;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "Creating the atmosphere's layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = 1;
  poolInfo.poolSizeCount = 3;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "Creating the atmosphere's pool");
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = pool_;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &layout_;
  check(vkAllocateDescriptorSets(device, &allocateInfo, &set_), "Allocating the atmosphere's set");

  const GpuImage* images[] = {&transmittance_, &multiple_, &skyView_};
  VkDescriptorImageInfo storage[3], sampled[3];
  VkWriteDescriptorSet writes[8]{};
  for (std::uint32_t i = 0; i < 3; ++i) {
    storage[i] = {VK_NULL_HANDLE, images[i]->view, VK_IMAGE_LAYOUT_GENERAL};
    sampled[i] = {sampler_, images[i]->view, VK_IMAGE_LAYOUT_GENERAL};
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &storage[i], nullptr, nullptr};
    writes[3 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 3 + i, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                     &sampled[i], nullptr, nullptr};
  }
  VkDescriptorBufferInfo lightingInfo{lighting_.buffer, 0, VK_WHOLE_SIZE};
  writes[6] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 6, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &lightingInfo, nullptr};
  VkDescriptorImageInfo roughInfo{VK_NULL_HANDLE, skyViewRough_.view, VK_IMAGE_LAYOUT_GENERAL};
  writes[7] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 7, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &roughInfo, nullptr, nullptr};
  vkUpdateDescriptorSets(device, 8, writes, 0, nullptr);

  VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Settings)};
  VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipelineLayoutInfo.setLayoutCount = 1;
  pipelineLayoutInfo.pSetLayouts = &layout_;
  pipelineLayoutInfo.pushConstantRangeCount = 1;
  pipelineLayoutInfo.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "Creating the atmosphere's pipeline layout");
  createPipelines(shaderCode("atmosphere"));
  computeOnce();
}

Atmosphere::~Atmosphere() {
  VkDevice device = gpu_.device();
  destroyPipelines();
  if (pipelineLayout_) vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
  if (pool_) vkDestroyDescriptorPool(device, pool_, nullptr);
  if (layout_) vkDestroyDescriptorSetLayout(device, layout_, nullptr);
  if (sampler_) vkDestroySampler(device, sampler_, nullptr);
  destroyBuffer(gpu_, lighting_);
  destroyImage(gpu_, transmittance_);
  destroyImage(gpu_, multiple_);
  destroyImage(gpu_, skyViewRough_);
  destroyImage(gpu_, skyView_);
}

void Atmosphere::createPipelines(std::span<const std::uint32_t> spirv) {
  transmittancePipeline_ = createComputePipeline(gpu_, spirv, "transmittanceMain", pipelineLayout_);
  multiplePipeline_ = createComputePipeline(gpu_, spirv, "multipleMain", pipelineLayout_);
  skyViewPipeline_ = createComputePipeline(gpu_, spirv, "skyViewMain", pipelineLayout_);
  skyViewSmoothPipeline_ = createComputePipeline(gpu_, spirv, "skyViewSmoothMain", pipelineLayout_);
  skyLightPipeline_ = createComputePipeline(gpu_, spirv, "skyLightMain", pipelineLayout_);
}

void Atmosphere::destroyPipelines() {
  for (VkPipeline* pipeline : {&transmittancePipeline_, &multiplePipeline_, &skyViewPipeline_, &skyViewSmoothPipeline_, &skyLightPipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
}

void Atmosphere::reloadShader(std::span<const std::uint32_t> spirv) {
  vkDeviceWaitIdle(gpu_.device());
  destroyPipelines();
  createPipelines(spirv);
  computeOnce();
}

// The pictures that depend only on the air: how much light gets through, then, from that, how
// much scatters more than once.
void Atmosphere::computeOnce() {
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    for (const GpuImage* image : {&transmittance_, &multiple_, &skyViewRough_, &skyView_}) {
      imageBarrier(commands, image->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                   VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    Settings none{};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &set_, 0, nullptr);
    vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(none), &none);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, transmittancePipeline_);
    vkCmdDispatch(commands, groups(kTransmittanceSize.width), groups(kTransmittanceSize.height), 1);
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, multiplePipeline_);
    vkCmdDispatch(commands, groups(kMultipleSize.width), groups(kMultipleSize.height), 1);
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  });
}

void Atmosphere::record(VkCommandBuffer commands, const Settings& settings) {
  // The last frame may still be reading the sky and the light while this one rewrites them.
  constexpr VkPipelineStageFlags2 readers = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
  memoryBarrier(commands, readers, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &set_, 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(settings), &settings);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, skyViewPipeline_);
  vkCmdDispatch(commands, groups(kSkyViewSize.width), groups(kSkyViewSize.height), 1);
  memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, skyViewSmoothPipeline_);
  vkCmdDispatch(commands, groups(kSkyViewSize.width), groups(kSkyViewSize.height), 1);
  memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, skyLightPipeline_);
  vkCmdDispatch(commands, 1, 1, 1);
  memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

}  // namespace archipelago::render
