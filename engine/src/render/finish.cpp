#include "render/finish.hpp"

#include "render/glare.hpp"
#include "render/shader_code.hpp"

#include <glm/gtc/packing.hpp>

#include <cstring>
#include <future>
#include <vector>

namespace archipelago::render {

Finish::Finish(Gpu& gpu, VkFormat outputFormat, const GpuBuffer& lighting) : gpu_(gpu), outputFormat_(outputFormat) {
  VkDevice device = gpu_.device();
  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_), "Creating the finish's sampler");

  constexpr VkShaderStageFlags stages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutBinding bindings[] = {
      {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
      {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stages, nullptr},
      {8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
  };
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 4;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "Creating the finish's layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = 1;
  poolInfo.poolSizeCount = 2;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "Creating the finish's pool");
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = pool_;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &layout_;
  check(vkAllocateDescriptorSets(device, &allocateInfo, &set_), "Allocating the finish's set");
  VkDescriptorBufferInfo lightingInfo{lighting.buffer, 0, VK_WHOLE_SIZE};
  // The same buffer twice: written by the measure, only read by the finish.
  VkWriteDescriptorSet writes[] = {
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 6, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &lightingInfo, nullptr},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 8, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &lightingInfo, nullptr},
  };
  vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
  createGlare();

  VkPushConstantRange push{stages, 0, sizeof(Constants)};
  VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipelineLayoutInfo.setLayoutCount = 1;
  pipelineLayoutInfo.pSetLayouts = &layout_;
  pipelineLayoutInfo.pushConstantRangeCount = 1;
  pipelineLayoutInfo.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "Creating the finish's pipeline layout");
  createPipelines(shaderCode("finish"));
}

Finish::~Finish() {
  VkDevice device = gpu_.device();
  destroyPipelines();
  if (pipelineLayout_) vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
  if (pool_) vkDestroyDescriptorPool(device, pool_, nullptr);
  if (layout_) vkDestroyDescriptorSetLayout(device, layout_, nullptr);
  if (sampler_) vkDestroySampler(device, sampler_, nullptr);
  destroyImage(gpu_, glare_);
}

// The glare patterns, worked out once side by side, each the eye a moment apart, and kept as
// pictures of half-precision colors, with each smaller size averaged from the one before, so they
// shrink on screen without breaking up.
void Finish::createGlare() {
  constexpr int kSize = 512;
  constexpr std::uint32_t kLevels = 10;
  std::vector<std::future<std::vector<glm::vec4>>> working;
  for (std::uint32_t frame = 0; frame < kGlareFrames; ++frame) {
    working.push_back(std::async(std::launch::async, [frame] { return makeGlarePattern(kSize, frame + 1); }));
  }
  std::vector<glm::u16vec4> texels;
  for (auto& pattern : working) {
    std::vector<glm::vec4> level = pattern.get();
    for (int n = kSize; n >= 1; n /= 2) {
      for (const glm::vec4& c : level) texels.emplace_back(glm::packHalf1x16(c.r), glm::packHalf1x16(c.g), glm::packHalf1x16(c.b), glm::packHalf1x16(c.a));
      if (n == 1) break;
      std::vector<glm::vec4> half(static_cast<std::size_t>(n / 2) * (n / 2));
      for (int y = 0; y < n / 2; ++y) {
        for (int x = 0; x < n / 2; ++x) {
          auto at = [&](int i, int j) { return level[static_cast<std::size_t>(j) * n + i]; };
          half[static_cast<std::size_t>(y) * (n / 2) + x] = (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1)) * 0.25f;
        }
      }
      level = std::move(half);
    }
  }
  VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  imageInfo.imageType = VK_IMAGE_TYPE_2D;
  imageInfo.format = VK_FORMAT_R16G16B16A16_SFLOAT;
  imageInfo.extent = {kSize, kSize, 1};
  imageInfo.mipLevels = kLevels;
  imageInfo.arrayLayers = kGlareFrames;
  imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
  imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
  imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  check(vmaCreateImage(gpu_.allocator(), &imageInfo, &allocation, &glare_.image, &glare_.allocation, nullptr), "Creating the glare pattern");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = glare_.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  viewInfo.format = imageInfo.format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kLevels, 0, kGlareFrames};
  check(vkCreateImageView(gpu_.device(), &viewInfo, nullptr, &glare_.view), "Creating the glare pattern's view");
  VkDeviceSize bytes = texels.size() * sizeof(glm::u16vec4);
  GpuBuffer staging = createBuffer(gpu_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(staging.mapped, texels.data(), bytes);
  vmaFlushAllocation(gpu_.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    imageBarrier(commands, glare_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize offset = 0;
    for (std::uint32_t frame = 0; frame < kGlareFrames; ++frame) {
      for (std::uint32_t mip = 0, n = kSize; mip < kLevels; ++mip, n /= 2) {
        VkBufferImageCopy region{};
        region.bufferOffset = offset;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, frame, 1};
        region.imageExtent = {n, n, 1};
        regions.push_back(region);
        offset += VkDeviceSize{n} * n * sizeof(glm::u16vec4);
      }
    }
    vkCmdCopyBufferToImage(commands, staging.buffer, glare_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<std::uint32_t>(regions.size()), regions.data());
    imageBarrier(commands, glare_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  });
  destroyBuffer(gpu_, staging);
  VkDescriptorImageInfo info{sampler_, glare_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 9, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             &info, nullptr, nullptr};
  vkUpdateDescriptorSets(gpu_.device(), 1, &write, 0, nullptr);
}

void Finish::setPicture(VkImageView picture) {
  VkDescriptorImageInfo info{sampler_, picture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 7, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             &info, nullptr, nullptr};
  vkUpdateDescriptorSets(gpu_.device(), 1, &write, 0, nullptr);
}

void Finish::createPipelines(std::span<const std::uint32_t> spirv) {
  VkDevice device = gpu_.device();
  exposurePipeline_ = createComputePipeline(gpu_, spirv, "exposureMain", pipelineLayout_);

  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = spirv.size_bytes();
  moduleInfo.pCode = spirv.data();
  VkShaderModule module;
  check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading shaders");
  VkPipelineShaderStageCreateInfo shaderStages[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module, "vertexMain", nullptr},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module, "fragmentMain", nullptr},
  };
  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rasterization.polygonMode = VK_POLYGON_MODE_FILL;
  rasterization.cullMode = VK_CULL_MODE_NONE;
  rasterization.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  VkPipelineColorBlendAttachmentState blendAttachment{};
  blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &blendAttachment;
  VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamicStates;
  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &outputFormat_;
  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &rendering;
  info.stageCount = 2;
  info.pStages = shaderStages;
  info.pVertexInputState = &vertexInput;
  info.pInputAssemblyState = &inputAssembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &rasterization;
  info.pMultisampleState = &multisample;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  info.layout = pipelineLayout_;
  check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &finishPipeline_), "Creating the finish pipeline");
  vkDestroyShaderModule(device, module, nullptr);
}

void Finish::destroyPipelines() {
  for (VkPipeline* pipeline : {&exposurePipeline_, &finishPipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
}

void Finish::reloadShader(std::span<const std::uint32_t> spirv) {
  vkDeviceWaitIdle(gpu_.device());
  destroyPipelines();
  createPipelines(spirv);
}

void Finish::recordExposure(VkCommandBuffer commands, const Constants& constants) {
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &set_, 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, exposurePipeline_);
  vkCmdDispatch(commands, 1, 1, 1);
  memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

void Finish::recordFinish(VkCommandBuffer commands, const Constants& constants) {
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &set_, 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, finishPipeline_);
  vkCmdDraw(commands, 3, 1, 0, 0);
}

}  // namespace archipelago::render
