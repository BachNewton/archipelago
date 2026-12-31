#include "render/clouds.hpp"

#include "render/shader_code.hpp"

#include <algorithm>
#include <cmath>

namespace archipelago::render {
namespace {

constexpr VkFormat kPictureFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kNoiseFormat = VK_FORMAT_R8G8B8A8_UNORM;
// Where clouds stand is read to the meter, finer than eight bits hold.
constexpr VkFormat kWeatherFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
// The noise boxes' sizes, in points along each side: the billows, the detail that frays their
// edges, and the flat pattern of where clouds stand.
constexpr std::uint32_t kShapeSize = 128;
constexpr std::uint32_t kDetailSize = 32;
constexpr std::uint32_t kWeatherSize = 512;
// The shadow picture: how much sunlight gets down through the clouds, over a square of ground this
// wide, in meters, that follows the camera, about 50 m a point. Beyond it shadows give way to their
// average, the picture's smallest copy.
constexpr VkFormat kShadeFormat = VK_FORMAT_R8_UNORM;
constexpr std::uint32_t kShadeSize = 768;
constexpr float kShadeSpan = 40000.0f;
// The lowest the sun casts shadows from, as the sine of its height: lower, a ray of sunlight
// crosses more of the layer than the picture's steps can follow, and shadows fade into their
// average by half this.
constexpr float kLowestSun = 0.12f;
// The shaders that read the settings: those drawing the clouds, and those working their noise out.
constexpr VkShaderStageFlags kSettingsStages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

void levelBarrier(VkCommandBuffer commands, VkImage image, std::uint32_t level, std::uint32_t levelCount, VkImageLayout from,
                  VkImageLayout to, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                  VkAccessFlags2 dstAccess) {
  VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  barrier.srcStageMask = srcStage;
  barrier.srcAccessMask = srcAccess;
  barrier.dstStageMask = dstStage;
  barrier.dstAccessMask = dstAccess;
  barrier.oldLayout = from;
  barrier.newLayout = to;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, levelCount, 0, 1};
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commands, &dependency);
}

// Fills a picture's smaller copies, each averaged from the one before. Its full size is in the
// transfer-source layout, the copies in `from`, last used by `stage`; all end in the
// transfer-source layout.
void averageDown(VkCommandBuffer commands, VkImage image, std::uint32_t size, std::uint32_t levels, bool flat, VkImageLayout from,
                 VkPipelineStageFlags2 stage) {
  constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
  for (std::uint32_t level = 1; level < levels; ++level) {
    levelBarrier(commands, image, level, 1, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, stage, VK_ACCESS_2_NONE, transfer,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT);
    auto larger = static_cast<std::int32_t>(std::max(size >> (level - 1), 1u));
    auto smaller = static_cast<std::int32_t>(std::max(size >> level, 1u));
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
    blit.srcOffsets[1] = {larger, larger, flat ? 1 : larger};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
    blit.dstOffsets[1] = {smaller, smaller, flat ? 1 : smaller};
    vkCmdBlitImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    levelBarrier(commands, image, level, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, transfer,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
  }
}

VkWriteDescriptorSet imageWrite(VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* info) {
  return {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, binding, 0, 1, type, info, nullptr, nullptr};
}

}  // namespace

CloudRenderer::CloudRenderer(Gpu& gpu, VkDescriptorSetLayout frameLayout, VkFormat sceneFormat) : gpu_(gpu), sceneFormat_(sceneFormat) {
  VkDevice device = gpu_.device();
  constexpr VkImageUsageFlags worked = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  shape_ = createNoise(kShapeSize, false, kNoiseFormat, worked, true);
  detail_ = createNoise(kDetailSize, false, kNoiseFormat, worked, true);
  weather_ = createNoise(kWeatherSize, true, kWeatherFormat, worked, false);
  shade_ = createNoise(kShadeSize, true, kShadeFormat,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, true);

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &noiseSampler_), "Creating the clouds' noise sampler");
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &shadeSampler_), "Creating the cloud shadows' sampler");
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.maxLod = 0.0f;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &pictureSampler_), "Creating the cloud picture's sampler");
  // The scene's depth is read as it is, a pixel at a time: blended across an edge it would be the
  // depth of nothing there.
  samplerInfo.magFilter = VK_FILTER_NEAREST;
  samplerInfo.minFilter = VK_FILTER_NEAREST;
  check(vkCreateSampler(device, &samplerInfo, nullptr, &depthSampler_), "Creating the clouds' depth sampler");

  VkDescriptorSetLayoutBinding bindings[9];
  for (std::uint32_t i = 0; i < 5; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  for (std::uint32_t i = 5; i < 8; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  bindings[8] = {8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 9;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "Creating the clouds' layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight * 6}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kFramesInFlight * 3}};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = kFramesInFlight;
  poolInfo.poolSizeCount = 2;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "Creating the clouds' pool");
  std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
  layouts.fill(layout_);
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = pool_;
  allocateInfo.descriptorSetCount = kFramesInFlight;
  allocateInfo.pSetLayouts = layouts.data();
  check(vkAllocateDescriptorSets(device, &allocateInfo, sets_.data()), "Allocating the clouds' sets");

  // The noise and the shadow picture are the same for every frame; the depth and the cloud picture
  // are set as each is drawn.
  const Noise* noises[] = {&shape_, &detail_, &weather_};
  for (VkDescriptorSet set : sets_) {
    VkDescriptorImageInfo sampled[3], stored[3];
    VkDescriptorImageInfo shade{shadeSampler_, shade_.image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[7];
    writes[6] = imageWrite(set, 8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shade);
    for (std::uint32_t i = 0; i < 3; ++i) {
      sampled[i] = {noiseSampler_, noises[i]->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      stored[i] = {VK_NULL_HANDLE, noises[i]->store, VK_IMAGE_LAYOUT_GENERAL};
      writes[i] = imageWrite(set, i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &sampled[i]);
      writes[3 + i] = imageWrite(set, 5 + i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &stored[i]);
    }
    vkUpdateDescriptorSets(device, 7, writes, 0, nullptr);
  }

  VkDescriptorSetLayout setLayouts[] = {frameLayout, layout_};
  VkPushConstantRange push{kSettingsStages, 0, sizeof(Settings)};
  VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipelineLayoutInfo.setLayoutCount = 2;
  pipelineLayoutInfo.pSetLayouts = setLayouts;
  pipelineLayoutInfo.pushConstantRangeCount = 1;
  pipelineLayoutInfo.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "Creating the clouds' pipeline layout");
  createPipelines(shaderCode("clouds"));
}

CloudRenderer::~CloudRenderer() {
  VkDevice device = gpu_.device();
  destroyPipelines();
  if (pipelineLayout_) vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
  if (pool_) vkDestroyDescriptorPool(device, pool_, nullptr);
  if (layout_) vkDestroyDescriptorSetLayout(device, layout_, nullptr);
  for (VkSampler sampler : {noiseSampler_, depthSampler_, pictureSampler_, shadeSampler_}) {
    if (sampler) vkDestroySampler(device, sampler, nullptr);
  }
  destroyImage(gpu_, picture_);
  destroyNoise(shape_);
  destroyNoise(detail_);
  destroyNoise(weather_);
  destroyNoise(shade_);
}

std::uint64_t CloudRenderer::pictureBytes() const {
  return std::uint64_t{pictureSize_.width} * pictureSize_.height * 8 + std::uint64_t{kShadeSize} * kShadeSize;
}

CloudRenderer::Noise CloudRenderer::createNoise(std::uint32_t size, bool flat, VkFormat format, VkImageUsageFlags usage, bool smaller) {
  Noise noise;
  noise.size = size;
  noise.flat = flat;
  // Smaller copies, for reading it blurred: a box of noise where steps are far apart, the shadow
  // picture down to its average.
  while (smaller && (size >> noise.levels) > 0) ++noise.levels;
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = flat ? VK_IMAGE_TYPE_2D : VK_IMAGE_TYPE_3D;
  info.format = format;
  info.extent = {size, size, flat ? 1 : size};
  info.mipLevels = noise.levels;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  check(vmaCreateImage(gpu_.allocator(), &info, &allocation, &noise.image.image, &noise.image.allocation, nullptr), "Creating the clouds' noise");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = noise.image.image;
  viewInfo.viewType = flat ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_3D;
  viewInfo.format = info.format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, noise.levels, 0, 1};
  check(vkCreateImageView(gpu_.device(), &viewInfo, nullptr, &noise.image.view), "Creating the clouds' noise view");
  viewInfo.subresourceRange.levelCount = 1;
  check(vkCreateImageView(gpu_.device(), &viewInfo, nullptr, &noise.store), "Creating the clouds' noise view");
  return noise;
}

void CloudRenderer::destroyNoise(Noise& noise) {
  if (noise.store) vkDestroyImageView(gpu_.device(), noise.store, nullptr);
  noise.store = VK_NULL_HANDLE;
  destroyImage(gpu_, noise.image);
}

// Works the noise out, then each box's smaller copies, each averaged from the one before.
void CloudRenderer::recordNoise(VkCommandBuffer commands) {
  constexpr VkPipelineStageFlags2 compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
  Noise* noises[] = {&shape_, &detail_, &weather_};
  VkPipeline pipelines[] = {shapePipeline_, detailPipeline_, weatherPipeline_};
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 1, 1, &sets_[0], 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, kSettingsStages, 0, sizeof(settings_), &settings_);
  for (std::size_t i = 0; i < 3; ++i) {
    const Noise& noise = *noises[i];
    VkImage image = noise.image.image;
    levelBarrier(commands, image, 0, noise.levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_NONE, compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    std::uint32_t groups = (noise.size + 7) / 8;
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[i]);
    vkCmdDispatch(commands, groups, groups, noise.flat ? 1 : groups);
    levelBarrier(commands, image, 0, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, compute,
                 VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    averageDown(commands, image, noise.size, noise.levels, noise.flat, VK_IMAGE_LAYOUT_GENERAL, compute);
    levelBarrier(commands, image, 0, noise.levels, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, transfer,
                 VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  }
}

// Draws the shadow picture, then its smaller copies. The settings and the sets are bound already.
void CloudRenderer::recordShade(VkCommandBuffer commands) {
  constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
  constexpr VkPipelineStageFlags2 drawing = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr VkPipelineStageFlags2 reading = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
  VkImage image = shade_.image.image;
  // The barriers also wait for the last frame's reading of the picture before drawing over it.
  levelBarrier(commands, image, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, reading | drawing, VK_ACCESS_2_NONE, drawing,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = shade_.store;
  color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // every point is drawn
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
  rendering.renderArea = {{0, 0}, {kShadeSize, kShadeSize}};
  rendering.layerCount = 1;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &color;
  vkCmdBeginRendering(commands, &rendering);
  VkViewport viewport{0.0f, 0.0f, static_cast<float>(kShadeSize), static_cast<float>(kShadeSize), 0.0f, 1.0f};
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, shadePipeline_);
  vkCmdDraw(commands, 3, 1, 0, 0);
  vkCmdEndRendering(commands);
  levelBarrier(commands, image, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, drawing,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
  averageDown(commands, image, shade_.size, shade_.levels, true, VK_IMAGE_LAYOUT_UNDEFINED, reading);
  levelBarrier(commands, image, 0, shade_.levels, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, transfer,
               VK_ACCESS_2_TRANSFER_READ_BIT, reading, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void CloudRenderer::createPipelines(std::span<const std::uint32_t> spirv) {
  VkDevice device = gpu_.device();
  shapePipeline_ = createComputePipeline(gpu_, spirv, "shapeNoiseMain", pipelineLayout_);
  detailPipeline_ = createComputePipeline(gpu_, spirv, "detailNoiseMain", pipelineLayout_);
  weatherPipeline_ = createComputePipeline(gpu_, spirv, "weatherMain", pipelineLayout_);

  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = spirv.size_bytes();
  moduleInfo.pCode = spirv.data();
  VkShaderModule module;
  check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading shaders");
  // Each draws one picture-covering triangle from no vertex data: the march into the cloud picture,
  // the blend onto the scene's, adding the clouds' light to what shows through them, and the
  // clouds' shadows into theirs.
  auto create = [&](const char* fragment, VkFormat format, bool blending) {
    VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module, "vertexMain", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module, fragment, nullptr},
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
    if (blending) {
      // The clouds' light, plus what was there times how much shows through; how much shows through
      // is left in its alpha, which tells the exposure's measure where the clouds are.
      blendAttachment.blendEnable = VK_TRUE;
      blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
      blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
      blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
      blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;
    VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format;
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
    VkPipeline pipeline = VK_NULL_HANDLE;
    check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "Creating a cloud pipeline");
    return pipeline;
  };
  marchPipeline_ = create("marchFragment", kPictureFormat, false);
  blendPipeline_ = create("blendFragment", sceneFormat_, true);
  shadePipeline_ = create("shadeFragment", kShadeFormat, false);
  vkDestroyShaderModule(device, module, nullptr);
}

void CloudRenderer::destroyPipelines() {
  for (VkPipeline* pipeline : {&marchPipeline_, &blendPipeline_, &shadePipeline_, &shapePipeline_, &detailPipeline_, &weatherPipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
}

void CloudRenderer::reloadShader(std::span<const std::uint32_t> spirv) {
  vkDeviceWaitIdle(gpu_.device());
  destroyPipelines();
  createPipelines(spirv);
  noiseMade_ = false;  // the noise is the shader's too
}

CloudRenderer::ShadePlacement CloudRenderer::shadePlacement(const Clouds& clouds, glm::vec3 camera, glm::vec3 toSun) {
  // The square follows the camera, a whole point at a time, so shadows don't shimmer as it moves.
  // Its middle is where the sunlight reaching the ground under the camera crosses the bases' height.
  toSun = glm::normalize(toSun);
  glm::vec2 level(toSun.x, toSun.z);
  float flat = glm::length(level);
  float rise = std::max(toSun.y, kLowestSun);
  ShadePlacement placement;
  placement.sunward = flat > 1e-5f ? glm::vec3(level.x / flat * std::sqrt(1.0f - rise * rise), rise, level.y / flat * std::sqrt(1.0f - rise * rise))
                                   : glm::vec3(0.0f, 1.0f, 0.0f);
  float point = kShadeSpan / static_cast<float>(kShadeSize);
  glm::vec2 middle = glm::vec2(camera.x, camera.z) + glm::vec2(placement.sunward.x, placement.sunward.z) * (clouds.base / placement.sunward.y);
  placement.middle = glm::floor(middle / point + 0.5f) * point;
  placement.perMeter = 1.0f / kShadeSpan;
  placement.distinct = glm::smoothstep(0.5f * kLowestSun, kLowestSun, toSun.y);
  return placement;
}

void CloudRenderer::shade(VkCommandBuffer commands, const Clouds& clouds, const Frame& frame) {
  float scale = std::clamp(clouds.quality.scale, 0.1f, 1.0f);
  VkExtent2D wanted{std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(frame.size.width) * scale))),
                    std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(frame.size.height) * scale)))};
  if (wanted.width != pictureSize_.width || wanted.height != pictureSize_.height) {
    if (picture_.image) frame.retire(picture_);
    picture_ = createImage(gpu_, kPictureFormat, wanted, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT);
    pictureSize_ = wanted;
  }
  // Nothing in flight uses this frame's set any more, so it can point at this frame's pictures.
  VkDescriptorSet set = sets_[frame.index % kFramesInFlight];
  VkDescriptorImageInfo depthInfo{depthSampler_, frame.depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo pictureInfo{pictureSampler_, picture_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet writes[] = {imageWrite(set, 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo),
                                   imageWrite(set, 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &pictureInfo)};
  vkUpdateDescriptorSets(gpu_.device(), 2, writes, 0, nullptr);
  settings_.layer = glm::vec4(clouds.base, std::max(clouds.thickness, 1.0f), std::clamp(clouds.coverage, 0.0f, 1.0f), std::max(clouds.density, 0.0f));
  settings_.drift = glm::vec4(clouds.drift, 0.0f, 0.0f);
  settings_.march = glm::vec4(static_cast<float>(std::clamp(clouds.quality.steps, 8, 512)),
                              static_cast<float>(std::clamp(clouds.quality.sunSteps, 1, 16)), static_cast<float>(clouds.noise),
                              clouds.sunbeams ? 1.0f : 0.0f);
  settings_.picture = glm::vec4(static_cast<float>(wanted.width), static_cast<float>(wanted.height),
                                2.0f * std::tan(0.5f * frame.verticalFov) / static_cast<float>(wanted.height), 0.0f);
  ShadePlacement placement = shadePlacement(clouds, frame.camera, frame.toSun);
  settings_.shade = glm::vec4(placement.middle, placement.perMeter, placement.distinct);
  settings_.shadeSun = glm::vec4(placement.sunward, std::max(clouds.haze, 0.0f));
  // The noise is worked out again when the scene asks for another kind.
  if (!noiseMade_ || noiseKind_ != clouds.noise) {
    recordNoise(commands);
    noiseMade_ = true;
    noiseKind_ = clouds.noise;
  }

  VkDescriptorSet sets[] = {frame.frameSet, set};
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 2, sets, 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, kSettingsStages, 0, sizeof(settings_), &settings_);
  if (frame.begun) frame.begun();
  recordShade(commands);
  if (frame.ending) frame.ending();
}

void CloudRenderer::march(VkCommandBuffer commands, const Frame& frame) {
  VkExtent2D wanted = pictureSize_;
  // The barrier also waits for the last frame's reading of the picture before drawing over it.
  imageBarrier(commands, picture_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = picture_.view;
  color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // every pixel is drawn
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
  rendering.renderArea = {{0, 0}, wanted};
  rendering.layerCount = 1;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &color;
  vkCmdBeginRendering(commands, &rendering);
  VkViewport viewport{0.0f, 0.0f, static_cast<float>(wanted.width), static_cast<float>(wanted.height), 0.0f, 1.0f};
  VkRect2D scissor{{0, 0}, wanted};
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &scissor);
  if (frame.begun) frame.begun();
  VkDescriptorSet sets[] = {frame.frameSet, sets_[frame.index % kFramesInFlight]};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, marchPipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 2, sets, 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, kSettingsStages, 0, sizeof(settings_), &settings_);
  vkCmdDraw(commands, 3, 1, 0, 0);
  if (frame.ending) frame.ending();
  vkCmdEndRendering(commands);
  imageBarrier(commands, picture_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void CloudRenderer::blend(VkCommandBuffer commands, const Frame& frame) {
  VkDescriptorSet sets[] = {frame.frameSet, sets_[frame.index % kFramesInFlight]};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 2, sets, 0, nullptr);
  vkCmdPushConstants(commands, pipelineLayout_, kSettingsStages, 0, sizeof(settings_), &settings_);
  vkCmdDraw(commands, 3, 1, 0, 0);
}

}  // namespace archipelago::render
