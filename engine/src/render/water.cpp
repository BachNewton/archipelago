#include "render/water.hpp"

#include "render/shader_code.hpp"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

namespace archipelago::render {
namespace {

constexpr std::uint32_t kMaxWaves = 40;
constexpr float kGravity = 9.81f;
// The surface moves up to this far from the camera; beyond, the waves only shade it.
constexpr float kMovingReach = 400.0f;

// Matches Wave and WaterData in water.slang.
struct WaveData {
  glm::vec4 shape;
  glm::vec4 motion;
};
struct WaterData {
  glm::vec4 surface;
  glm::vec4 absorption;
  glm::vec4 scattering;
  glm::vec4 ground;
  glm::vec4 placement;
  WaveData waves[kMaxWaves];
};

// The same small pseudo-random sequence every run, so the waves are the same every run.
class Random {
 public:
  float next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return static_cast<float>(state_ & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
  }
  float between(float low, float high) { return low + (high - low) * next(); }

 private:
  std::uint32_t state_ = 0x2545F491u;
};

// The waves the wind raises: a dozen long ones that move the surface, from a few meters (more, the
// stronger the wind) down to half a meter, heading mostly the way it blows; and shorter waves,
// spread more widely, that only shade it. Each is about as steep as wind-driven waves are, the
// longest a little steeper; their crests sharpen together without ever folding over.
std::uint32_t wavesFor(glm::vec2 wind, WaveData* waves) {
  float speed = glm::length(wind);
  float heading = speed > 1e-3f ? std::atan2(wind.y, wind.x) : 0.0f;
  float calm = std::clamp(speed / 6.0f, 0.15f, 1.6f);
  float longest = 1.5f + 0.25f * speed * speed;
  Random random;
  constexpr std::uint32_t kMoving = 12;
  float sharpness = 0.65f;
  for (std::uint32_t i = 0; i < kMaxWaves; ++i) {
    bool moving = i < kMoving;
    float length = moving ? longest * std::pow(0.78f, static_cast<float>(i)) : 0.55f * std::pow(0.86f, static_cast<float>(i - kMoving));
    float wavenumber = 2.0f * std::numbers::pi_v<float> / length;
    float spread = moving ? 0.5f + 0.06f * static_cast<float>(i) : 1.1f;
    float angle = heading + random.between(-spread, spread);
    float steepness = (moving ? 0.07f - 0.002f * static_cast<float>(i) : 0.045f) * calm;
    float height = steepness / wavenumber;
    float omega = std::sqrt(kGravity * wavenumber);
    float crest = moving ? sharpness / (wavenumber * height * static_cast<float>(kMoving)) : 0.0f;
    waves[i].shape = glm::vec4(std::cos(angle), std::sin(angle), wavenumber, height);
    waves[i].motion = glm::vec4(omega, random.between(0.0f, 6.2832f), std::min(crest, 1.0f), moving ? 1.0f : 0.0f);
  }
  return kMaxWaves;
}

}  // namespace

WaterRenderer::WaterRenderer(Gpu& gpu, VkDescriptorSetLayout frameLayout, Target target)
    : gpu_(gpu), target_(target), frameLayout_(frameLayout) {
  VkDevice device = gpu_.device();
  VkDescriptorSetLayoutBinding bindings[] = {
      {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
  };
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 2;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "Creating the water's layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight}};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = kFramesInFlight;
  poolInfo.poolSizeCount = 2;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "Creating the water's pool");
  std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
  layouts.fill(layout_);
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = pool_;
  allocateInfo.descriptorSetCount = kFramesInFlight;
  allocateInfo.pSetLayouts = layouts.data();
  check(vkAllocateDescriptorSets(device, &allocateInfo, sets_.data()), "Allocating the water's sets");

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_), "Creating the water's sampler");

  // No height map: one texel, which the shader never reads, there to have something bound.
  none_ = createImage(gpu_, VK_FORMAT_R16_SFLOAT, {1, 1}, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT);
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    imageBarrier(commands, none_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkClearColorValue zero{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(commands, none_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    imageBarrier(commands, none_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  });

  for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
    data_[i] = createBuffer(gpu_, sizeof(WaterData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    VkDescriptorBufferInfo bufferInfo{data_[i].buffer, 0, sizeof(WaterData)};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr,
                               &bufferInfo, nullptr};
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    setHeightMap(i, none_.view);
  }

  // The rings: a point in the middle, then rings 20 cm apart out to 12 meters, then each 5% further
  // out than the one before, to 6 kilometers, where the waves are far below a pixel, then each 15%
  // further out to 10,000 kilometers, so the water reaches the horizon from any height with no
  // edge for the sky to show under. Each ring has the same number of points, so its triangles
  // grow with distance as they shrink on screen.
  std::vector<glm::vec2> points{{0.0f, 0.0f}};
  std::vector<float> radii;
  for (float r = 0.2f; r < 12.0f; r += 0.2f) radii.push_back(r);
  for (float r = 12.0f; r < 6000.0f; r *= 1.05f) radii.push_back(r);
  for (float r = 6000.0f; r < 1.15e7f; r *= 1.15f) radii.push_back(r);
  constexpr std::uint32_t kAround = 192;
  for (float r : radii) {
    for (std::uint32_t a = 0; a < kAround; ++a) {
      float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(a) / kAround;
      points.push_back({r * std::cos(angle), r * std::sin(angle)});
    }
  }
  std::vector<std::uint32_t> indices;
  // Counter-clockwise seen from above: the water is drawn from both sides anyway.
  for (std::uint32_t a = 0; a < kAround; ++a) indices.insert(indices.end(), {0u, 1 + (a + 1) % kAround, 1 + a});
  for (std::uint32_t ring = 0; ring + 1 < radii.size(); ++ring) {
    std::uint32_t inner = 1 + ring * kAround, outer = inner + kAround;
    for (std::uint32_t a = 0; a < kAround; ++a) {
      std::uint32_t next = (a + 1) % kAround;
      indices.insert(indices.end(), {inner + a, inner + next, outer + a, outer + a, inner + next, outer + next});
    }
  }
  indexCount_ = static_cast<std::uint32_t>(indices.size());
  vertices_ = createBuffer(gpu_, points.size() * sizeof(glm::vec2), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(vertices_.mapped, points.data(), points.size() * sizeof(glm::vec2));
  indices_ = createBuffer(gpu_, indices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(indices_.mapped, indices.data(), indices.size() * sizeof(std::uint32_t));
  vmaFlushAllocation(gpu_.allocator(), vertices_.allocation, 0, VK_WHOLE_SIZE);
  vmaFlushAllocation(gpu_.allocator(), indices_.allocation, 0, VK_WHOLE_SIZE);

  VkDescriptorSetLayout setLayouts[] = {frameLayout_, layout_};
  VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipelineLayoutInfo.setLayoutCount = 2;
  pipelineLayoutInfo.pSetLayouts = setLayouts;
  check(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "Creating the water's pipeline layout");
  if (gpu_.dualSourceBlending()) createPipeline(shaderCode("water"));
}

WaterRenderer::~WaterRenderer() {
  VkDevice device = gpu_.device();
  if (pipeline_) vkDestroyPipeline(device, pipeline_, nullptr);
  if (pipelineLayout_) vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
  if (pool_) vkDestroyDescriptorPool(device, pool_, nullptr);
  if (layout_) vkDestroyDescriptorSetLayout(device, layout_, nullptr);
  if (sampler_) vkDestroySampler(device, sampler_, nullptr);
  for (GpuBuffer& buffer : data_) destroyBuffer(gpu_, buffer);
  destroyBuffer(gpu_, vertices_);
  destroyBuffer(gpu_, indices_);
  destroyImage(gpu_, heights_);
  destroyImage(gpu_, none_);
  for (GpuImage& image : oldHeights_) destroyImage(gpu_, image);
}

void WaterRenderer::setHeightMap(std::uint32_t frame, VkImageView view) {
  if (bound_[frame] == view) return;
  VkDescriptorImageInfo info{sampler_, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[frame], 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             &info, nullptr, nullptr};
  vkUpdateDescriptorSets(gpu_.device(), 1, &write, 0, nullptr);
  bound_[frame] = view;
}

void WaterRenderer::setSamples(VkSampleCountFlagBits samples) {
  target_.samples = samples;
  reloadShader(shaderCode("water"));
}

void WaterRenderer::reloadShader(std::span<const std::uint32_t> spirv) {
  if (!gpu_.dualSourceBlending()) return;
  vkDeviceWaitIdle(gpu_.device());
  if (pipeline_) vkDestroyPipeline(gpu_.device(), pipeline_, nullptr);
  pipeline_ = VK_NULL_HANDLE;
  createPipeline(spirv);
}

void WaterRenderer::prepare(VkCommandBuffer commands, std::uint32_t frame, const Water& water, glm::vec3 camera,
                            const std::function<void(GpuBuffer)>& retire) {
  frame %= kFramesInFlight;
  // A new height map is copied to the GPU, as half-precision heights.
  const HeightMap* map = water.ground.get();
  if (map && (map != heightMapAddress_ || heightMap_.lock() != water.ground) && map->resolution > 0 &&
      map->heights.size() >= std::size_t{map->resolution} * map->resolution) {
    if (heights_.image) oldHeights_.push_back(heights_);
    std::uint32_t n = map->resolution;
    heights_ = createImage(gpu_, VK_FORMAT_R16_SFLOAT, {n, n}, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT);
    GpuBuffer staging = createBuffer(gpu_, VkDeviceSize{n} * n * 2, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    auto* halves = static_cast<std::uint16_t*>(staging.mapped);
    for (std::size_t i = 0; i < std::size_t{n} * n; ++i) halves[i] = glm::packHalf1x16(map->heights[i]);
    vmaFlushAllocation(gpu_.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
    imageBarrier(commands, heights_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {n, n, 1};
    vkCmdCopyBufferToImage(commands, staging.buffer, heights_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    imageBarrier(commands, heights_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    retire(staging);
    heightMap_ = water.ground;
    heightMapAddress_ = map;
  }
  hasHeights_ = map && map == heightMapAddress_;
  setHeightMap(frame, hasHeights_ ? heights_.view : none_.view);

  WaterData data{};
  std::uint32_t count = wavesFor(water.wind, data.waves);
  data.surface = glm::vec4(water.level, water.time, kMovingReach, static_cast<float>(count));
  data.absorption = glm::vec4(water.absorption, 0.0f);
  data.scattering = glm::vec4(water.scattering, 0.0f);
  if (hasHeights_) data.ground = glm::vec4(map->corner, map->size, 1.0f);
  // The rings follow the camera in steps of their finest spacing, so the surface near it doesn't
  // slide through the waves as it moves.
  data.placement = glm::vec4(glm::floor(glm::vec2(camera.x, camera.z) / 0.2f) * 0.2f, 0.0f, 0.0f);
  std::memcpy(data_[frame].mapped, &data, sizeof(data));
  vmaFlushAllocation(gpu_.allocator(), data_[frame].allocation, 0, VK_WHOLE_SIZE);
}

std::uint64_t WaterRenderer::draw(VkCommandBuffer commands, std::uint32_t frame, VkDescriptorSet frameSet) {
  if (!pipeline_) return 0;
  frame %= kFramesInFlight;
  VkDescriptorSet sets[] = {frameSet, sets_[frame]};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 2, sets, 0, nullptr);
  VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(commands, 0, 1, &vertices_.buffer, &offset);
  vkCmdBindIndexBuffer(commands, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
  vkCmdDrawIndexed(commands, indexCount_, 1, 0, 0, 0);
  return indexCount_ / 3;
}

void WaterRenderer::createPipeline(std::span<const std::uint32_t> spirv) {
  VkDevice device = gpu_.device();
  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = spirv.size_bytes();
  moduleInfo.pCode = spirv.data();
  VkShaderModule module;
  check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading shaders");
  VkPipelineShaderStageCreateInfo stages[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module, "vertexMain", nullptr},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module, "fragmentMain", nullptr},
  };
  VkVertexInputBindingDescription binding{0, sizeof(glm::vec2), VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription attribute{0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertexInput.vertexBindingDescriptionCount = 1;
  vertexInput.pVertexBindingDescriptions = &binding;
  vertexInput.vertexAttributeDescriptionCount = 1;
  vertexInput.pVertexAttributeDescriptions = &attribute;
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
  multisample.rasterizationSamples = target_.samples;
  // Over everything drawn, so it's tested against their depth but leaves it as it is.
  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = VK_TRUE;
  depth.depthWriteEnable = VK_FALSE;
  depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
  // The water's light, added to what's behind it times how much of that still shows.
  VkPipelineColorBlendAttachmentState blendAttachment{};
  blendAttachment.blendEnable = VK_TRUE;
  blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
  blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_SRC1_COLOR;
  blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
  blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
  blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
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
  rendering.pColorAttachmentFormats = &target_.color;
  rendering.depthAttachmentFormat = target_.depth;
  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &rendering;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertexInput;
  info.pInputAssemblyState = &inputAssembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &rasterization;
  info.pMultisampleState = &multisample;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  info.layout = pipelineLayout_;
  check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_), "Creating the water pipeline");
  vkDestroyShaderModule(device, module, nullptr);
}

}  // namespace archipelago::render
