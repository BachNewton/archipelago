#include "ui/ui_renderer.hpp"

#include "render/renderer.hpp"
#include "render/shader_code.hpp"

#include <stb_image.h>

#include <algorithm>
#include <cstring>


namespace archipelago::ui {
namespace {

struct UiConstants {
  float scale[2];
  float translation[2];
};

constexpr std::uint32_t kMaxTextures = 256;

}  // namespace

UiRenderer::UiRenderer(render::Gpu& gpu, VkFormat colorFormat) : gpu_(gpu), colorFormat_(colorFormat) {
  VkDevice device = gpu_.device();

  VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 1;
  layoutInfo.pBindings = &binding;
  render::check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_), "Creating the UI descriptor layout");

  VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextures};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  poolInfo.maxSets = kMaxTextures;
  poolInfo.poolSizeCount = 1;
  poolInfo.pPoolSizes = &poolSize;
  render::check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_), "Creating the UI descriptor pool");

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  render::check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_), "Creating the UI sampler");

  createPipeline(render::shaderCode("ui"));

  const Rml::byte white[4] = {255, 255, 255, 255};
  white_ = createTexture(white, 1, 1);
}

UiRenderer::~UiRenderer() {
  vkDeviceWaitIdle(gpu_.device());
  for (Retired& retired : retired_) {
    if (retired.geometry) destroy(retired.geometry);
    if (retired.texture) destroy(retired.texture);
  }
  destroy(white_);
  VkDevice device = gpu_.device();
  vkDestroyPipeline(device, pipeline_, nullptr);
  vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
  vkDestroySampler(device, sampler_, nullptr);
  vkDestroyDescriptorPool(device, descriptorPool_, nullptr);
  vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
}

void UiRenderer::reloadShader(std::span<const std::uint32_t> spirv) {
  vkDeviceWaitIdle(gpu_.device());
  vkDestroyPipeline(gpu_.device(), pipeline_, nullptr);
  vkDestroyPipelineLayout(gpu_.device(), pipelineLayout_, nullptr);
  createPipeline(spirv);
}

void UiRenderer::createPipeline(std::span<const std::uint32_t> spirv) {
  VkDevice device = gpu_.device();
  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = spirv.size_bytes();
  moduleInfo.pCode = spirv.data();
  VkShaderModule module;
  render::check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading UI shaders");

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module, "vertexMain", nullptr};
  stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module, "fragmentMain", nullptr};

  VkVertexInputBindingDescription vertexBinding{0, sizeof(Rml::Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription attributes[] = {
      {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Rml::Vertex, position)},
      {1, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Rml::Vertex, colour)},
      {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Rml::Vertex, tex_coord)},
  };
  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertexInput.vertexBindingDescriptionCount = 1;
  vertexInput.pVertexBindingDescriptions = &vertexBinding;
  vertexInput.vertexAttributeDescriptionCount = 3;
  vertexInput.pVertexAttributeDescriptions = attributes;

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

  // Premultiplied alpha.
  VkPipelineColorBlendAttachmentState blendAttachment{};
  blendAttachment.blendEnable = VK_TRUE;
  blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
  blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
  blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
  blendAttachment.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &blendAttachment;

  VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamicStates;

  VkPushConstantRange pushRange{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(UiConstants)};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &setLayout_;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &pushRange;
  render::check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &pipelineLayout_), "Creating the UI pipeline layout");

  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &colorFormat_;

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
  render::check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_), "Creating the UI pipeline");
  vkDestroyShaderModule(device, module, nullptr);
}

void UiRenderer::beginCollecting(VkExtent2D size) {
  collecting_ = true;
  size_ = size;
  scissorEnabled_ = false;
  collected_.clear();
}

bool UiRenderer::Draw::sameAs(const Draw& other) const {
  return geometrySerial == other.geometrySerial && textureSerial == other.textureSerial && translation == other.translation &&
         scissor.offset.x == other.scissor.offset.x && scissor.offset.y == other.scissor.offset.y &&
         scissor.extent.width == other.scissor.extent.width && scissor.extent.height == other.scissor.extent.height;
}

bool UiRenderer::changed() const {
  if (size_.width != drawnSize_.width || size_.height != drawnSize_.height) return true;
  return !std::ranges::equal(collected_, drawn_, [](const Draw& a, const Draw& b) { return a.sameAs(b); });
}

void UiRenderer::draw(VkCommandBuffer commands, std::uint64_t frameNumber) {
  frame_ = frameNumber;
  releaseFinished();
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  UiConstants constants{{2.0f / static_cast<float>(std::max(1u, size_.width)), 2.0f / static_cast<float>(std::max(1u, size_.height))}, {}};
  for (const Draw& draw : collected_) {
    vkCmdSetScissor(commands, 0, 1, &draw.scissor);
    constants.translation[0] = draw.translation.x;
    constants.translation[1] = draw.translation.y;
    vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(constants), &constants);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &draw.texture->descriptor, 0, nullptr);
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commands, 0, 1, &draw.geometry->vertices.buffer, &offset);
    vkCmdBindIndexBuffer(commands, draw.geometry->indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(commands, draw.geometry->indexCount, 1, 0, 0, 0);
  }
  drawn_ = collected_;
  drawnSize_ = size_;
}

Rml::CompiledGeometryHandle UiRenderer::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
  auto* geometry = new Geometry();
  geometry->serial = nextSerial_++;
  geometry->vertices = render::createBuffer(gpu_, std::max<std::size_t>(vertices.size(), 1) * sizeof(Rml::Vertex),
                                            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  geometry->indices = render::createBuffer(gpu_, std::max<std::size_t>(indices.size(), 1) * sizeof(int), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                           VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(geometry->vertices.mapped, vertices.data(), vertices.size() * sizeof(Rml::Vertex));
  std::memcpy(geometry->indices.mapped, indices.data(), indices.size() * sizeof(int));
  vmaFlushAllocation(gpu_.allocator(), geometry->vertices.allocation, 0, VK_WHOLE_SIZE);
  vmaFlushAllocation(gpu_.allocator(), geometry->indices.allocation, 0, VK_WHOLE_SIZE);
  geometry->indexCount = static_cast<std::uint32_t>(indices.size());
  return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry);
}

void UiRenderer::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle textureHandle) {
  if (!collecting_ || size_.width == 0 || size_.height == 0) return;
  auto* geometry = reinterpret_cast<Geometry*>(handle);
  auto* texture = textureHandle ? reinterpret_cast<Texture*>(textureHandle) : white_;
  VkRect2D scissor = scissorEnabled_ ? scissor_ : VkRect2D{{0, 0}, size_};
  collected_.push_back({geometry, texture, geometry->serial, texture->serial, translation, scissor});
}

void UiRenderer::ReleaseGeometry(Rml::CompiledGeometryHandle handle) {
  retired_.push_back({frame_, reinterpret_cast<Geometry*>(handle), nullptr});
}

Rml::TextureHandle UiRenderer::LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) {
  auto found = images_.find(source);
  if (found == images_.end()) return 0;
  int width = 0, height = 0, channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(found->second.data(), static_cast<int>(found->second.size()), &width, &height, &channels, 4);
  if (!pixels) return 0;
  // RmlUi wants premultiplied alpha. The colours are sRGB, which an sRGB texture decodes when sampled.
  for (int i = 0; i < width * height; ++i) {
    stbi_uc* p = pixels + i * 4;
    for (int c = 0; c < 3; ++c) p[c] = static_cast<stbi_uc>((p[c] * p[3] + 127) / 255);
  }
  dimensions = {width, height};
  Texture* texture = createTexture(pixels, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), VK_FORMAT_R8G8B8A8_SRGB);
  stbi_image_free(pixels);
  return reinterpret_cast<Rml::TextureHandle>(texture);
}

Rml::TextureHandle UiRenderer::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) {
  return reinterpret_cast<Rml::TextureHandle>(
      createTexture(source.data(), static_cast<std::uint32_t>(dimensions.x), static_cast<std::uint32_t>(dimensions.y)));
}

void UiRenderer::ReleaseTexture(Rml::TextureHandle handle) {
  retired_.push_back({frame_, nullptr, reinterpret_cast<Texture*>(handle)});
}

void UiRenderer::EnableScissorRegion(bool enable) { scissorEnabled_ = enable; }

void UiRenderer::SetScissorRegion(Rml::Rectanglei region) {
  int left = std::clamp(region.Left(), 0, static_cast<int>(size_.width));
  int top = std::clamp(region.Top(), 0, static_cast<int>(size_.height));
  int right = std::clamp(region.Right(), left, static_cast<int>(size_.width));
  int bottom = std::clamp(region.Bottom(), top, static_cast<int>(size_.height));
  scissor_ = {{left, top}, {static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)}};
}

UiRenderer::Texture* UiRenderer::createTexture(const Rml::byte* rgba, std::uint32_t width, std::uint32_t height, VkFormat format) {
  auto* texture = new Texture();
  texture->serial = nextSerial_++;
  // Generated textures (font atlases) are UNORM: they're white with coverage in alpha, which an
  // sRGB decode would distort. Images are sRGB, decoded to linear when sampled.
  texture->image = render::createImage(gpu_, format, {width, height}, VK_SAMPLE_COUNT_1_BIT,
                                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
  VkDeviceSize bytes = VkDeviceSize{width} * height * 4;
  render::GpuBuffer staging =
      render::createBuffer(gpu_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(staging.mapped, rgba, bytes);
  vmaFlushAllocation(gpu_.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    render::imageBarrier(commands, texture->image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                         VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(commands, staging.buffer, texture->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    render::imageBarrier(commands, texture->image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  });
  render::destroyBuffer(gpu_, staging);

  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = descriptorPool_;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &setLayout_;
  render::check(vkAllocateDescriptorSets(gpu_.device(), &allocateInfo, &texture->descriptor), "Allocating a UI texture");
  VkDescriptorImageInfo imageInfo{sampler_, texture->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = texture->descriptor;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &imageInfo;
  vkUpdateDescriptorSets(gpu_.device(), 1, &write, 0, nullptr);
  return texture;
}

void UiRenderer::destroy(Geometry* geometry) {
  render::destroyBuffer(gpu_, geometry->vertices);
  render::destroyBuffer(gpu_, geometry->indices);
  delete geometry;
}

void UiRenderer::destroy(Texture* texture) {
  vkFreeDescriptorSets(gpu_.device(), descriptorPool_, 1, &texture->descriptor);
  render::destroyImage(gpu_, texture->image);
  delete texture;
}

void UiRenderer::releaseFinished() {
  // A resource released during frame N may be in use until frame N + frames in flight is done.
  std::erase_if(retired_, [&](const Retired& retired) {
    if (retired.frame + render::Renderer::kFramesInFlight >= frame_) return false;
    if (retired.geometry) destroy(retired.geometry);
    if (retired.texture) destroy(retired.texture);
    return true;
  });
}

}  // namespace archipelago::ui
