#include "render/renderer.hpp"

#include "render/shader_code.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>


namespace archipelago::render {
namespace {

struct Vertex {
  glm::vec3 position;
  glm::vec3 normal;
};

struct Instance {
  glm::vec4 transform[4];  // columns
  glm::vec4 color;         // alpha 0 marks a checkered surface
};

struct PushConstants {
  glm::vec4 viewProjection[4];  // columns
  glm::vec4 sunDirection;
  glm::vec4 cameraPosition;
  glm::vec4 skyColor;
};
static_assert(sizeof(PushConstants) <= 128, "Vulkan only guarantees 128 bytes of push constants");

constexpr std::uint32_t kCubeIndexCount = 36;

// A unit cube centered on the origin. Each face has its own corners so its normal is flat, and
// lists them counter-clockwise as seen from outside.
void buildCube(std::vector<Vertex>& vertices, std::vector<std::uint16_t>& indices) {
  struct Face {
    glm::vec3 normal, u, v;  // u × v = normal
  };
  constexpr Face faces[] = {
      {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
      {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},  {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
      {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},   {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
  };
  for (const Face& face : faces) {
    auto base = static_cast<std::uint16_t>(vertices.size());
    for (glm::vec2 corner : {glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, 1)}) {
      vertices.push_back({(face.normal + face.u * corner.x + face.v * corner.y) * 0.5f, face.normal});
    }
    for (int i : {0, 1, 2, 0, 2, 3}) indices.push_back(static_cast<std::uint16_t>(base + i));
  }
}

}  // namespace

Renderer::Renderer(Gpu& gpu, VkFormat colorFormat, VkExtent2D size, Mode mode)
    : gpu_(gpu), mode_(mode), colorFormat_(colorFormat), size_(size) {
  if (mode_ == Mode::InterfaceOnly) {
    createTargets();
    return;
  }
  VkPhysicalDeviceProperties properties;
  vkGetPhysicalDeviceProperties(gpu_.physicalDevice(), &properties);
  VkSampleCountFlags supported = properties.limits.framebufferColorSampleCounts & properties.limits.framebufferDepthSampleCounts;
  samples_ = (supported & VK_SAMPLE_COUNT_4_BIT) ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;

  std::vector<Vertex> vertices;
  std::vector<std::uint16_t> indices;
  buildCube(vertices, indices);
  cubeVertices_ = createBuffer(gpu_, vertices.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                               VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(cubeVertices_.mapped, vertices.data(), vertices.size() * sizeof(Vertex));
  cubeIndices_ = createBuffer(gpu_, indices.size() * sizeof(std::uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                              VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(cubeIndices_.mapped, indices.data(), indices.size() * sizeof(std::uint16_t));
  vmaFlushAllocation(gpu_.allocator(), cubeVertices_.allocation, 0, VK_WHOLE_SIZE);
  vmaFlushAllocation(gpu_.allocator(), cubeIndices_.allocation, 0, VK_WHOLE_SIZE);

  createPipeline(shaderCode("lit"));
  createTargets();
}

Renderer::~Renderer() {
  vkDeviceWaitIdle(gpu_.device());
  destroyTargets();
  for (GpuBuffer& buffer : instances_) destroyBuffer(gpu_, buffer);
  destroyBuffer(gpu_, cubeVertices_);
  destroyBuffer(gpu_, cubeIndices_);
  if (pipeline_) vkDestroyPipeline(gpu_.device(), pipeline_, nullptr);
  if (pipelineLayout_) vkDestroyPipelineLayout(gpu_.device(), pipelineLayout_, nullptr);
}

void Renderer::resize(VkExtent2D size) {
  if (size.width == size_.width && size.height == size_.height) return;
  vkDeviceWaitIdle(gpu_.device());
  destroyTargets();
  size_ = size;
  createTargets();
}

void Renderer::createTargets() {
  if (mode_ == Mode::InterfaceOnly) {
    resolved_ = createImage(gpu_, colorFormat_, size_, VK_SAMPLE_COUNT_1_BIT,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    return;
  }
  if (samples_ != VK_SAMPLE_COUNT_1_BIT) {
    multisampled_ = createImage(gpu_, colorFormat_, size_, samples_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                                VK_IMAGE_ASPECT_COLOR_BIT);
  }
  resolved_ = createImage(gpu_, colorFormat_, size_, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
  depth_ = createImage(gpu_, depthFormat_, size_, samples_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_DEPTH_BIT);
}

void Renderer::destroyTargets() {
  destroyImage(gpu_, multisampled_);
  destroyImage(gpu_, resolved_);
  destroyImage(gpu_, depth_);
}

void Renderer::reloadShader(std::span<const std::uint32_t> spirv) {
  if (mode_ == Mode::InterfaceOnly) return;
  vkDeviceWaitIdle(gpu_.device());
  vkDestroyPipeline(gpu_.device(), pipeline_, nullptr);
  vkDestroyPipelineLayout(gpu_.device(), pipelineLayout_, nullptr);
  createPipeline(spirv);
}

void Renderer::createPipeline(std::span<const std::uint32_t> spirv) {
  VkDevice device = gpu_.device();

  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = spirv.size_bytes();
  moduleInfo.pCode = spirv.data();
  VkShaderModule module;
  check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading shaders");

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module, "vertexMain", nullptr};
  stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module, "fragmentMain", nullptr};

  VkVertexInputBindingDescription bindings[] = {
      {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
      {1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE},
  };
  VkVertexInputAttributeDescription attributes[] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
      {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
      {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
      {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
      {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48},
      {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, color)},
  };
  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertexInput.vertexBindingDescriptionCount = 2;
  vertexInput.pVertexBindingDescriptions = bindings;
  vertexInput.vertexAttributeDescriptionCount = 7;
  vertexInput.pVertexAttributeDescriptions = attributes;

  VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rasterization.polygonMode = VK_POLYGON_MODE_FILL;
  rasterization.cullMode = VK_CULL_MODE_BACK_BIT;
  rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rasterization.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = samples_;

  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = VK_TRUE;
  depth.depthWriteEnable = VK_TRUE;
  depth.depthCompareOp = VK_COMPARE_OP_LESS;

  VkPipelineColorBlendAttachmentState blendAttachment{};
  blendAttachment.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &blendAttachment;

  VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamicStates;

  VkPushConstantRange pushRange{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &pushRange;
  check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &pipelineLayout_), "Creating the pipeline layout");

  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &colorFormat_;
  rendering.depthAttachmentFormat = depthFormat_;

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
  check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_), "Creating the pipeline");
  vkDestroyShaderModule(device, module, nullptr);
}

void Renderer::recordInterfaceOnly(VkCommandBuffer commands, const Scene& scene, const Overlay& overlay) {
  imageBarrier(commands, resolved_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = resolved_.view;
  color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  color.clearValue.color = {{scene.skyColor.r, scene.skyColor.g, scene.skyColor.b, 1.0f}};
  VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
  rendering.renderArea = {{0, 0}, size_};
  rendering.layerCount = 1;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &color;
  vkCmdBeginRendering(commands, &rendering);
  VkViewport viewport{0.0f, 0.0f, static_cast<float>(size_.width), static_cast<float>(size_.height), 0.0f, 1.0f};
  VkRect2D scissor{{0, 0}, size_};
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &scissor);
  if (overlay) overlay(commands);
  vkCmdEndRendering(commands);
  imageBarrier(commands, resolved_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
}

void Renderer::record(VkCommandBuffer commands, std::uint32_t frame, const Scene& scene, const Overlay& overlay) {
  if (mode_ == Mode::InterfaceOnly) {
    recordInterfaceOnly(commands, scene, overlay);
    return;
  }
  // This frame's instance data, growing the buffer when the scene outgrows it.
  GpuBuffer& instances = instances_[frame % kFramesInFlight];
  VkDeviceSize needed = std::max<std::size_t>(scene.boxes.size(), 1) * sizeof(Instance);
  if (instances.size < needed) {
    destroyBuffer(gpu_, instances);
    instances = createBuffer(gpu_, std::max(needed, VkDeviceSize{64} * sizeof(Instance)) * 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  }
  auto* instanceData = static_cast<Instance*>(instances.mapped);
  for (std::size_t i = 0; i < scene.boxes.size(); ++i) {
    const Box& box = scene.boxes[i];
    for (int c = 0; c < 4; ++c) instanceData[i].transform[c] = box.transform[c];
    instanceData[i].color = glm::vec4(box.color, box.surface == Surface::Checkered ? 0.0f : 1.0f);
  }
  vmaFlushAllocation(gpu_.allocator(), instances.allocation, 0, VK_WHOLE_SIZE);

  // Attachments start fresh each frame. The barriers also wait for the previous frame's copy
  // out of the resolved image to finish before drawing over it.
  imageBarrier(commands, resolved_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  if (multisampled_.image) {
    imageBarrier(commands, multisampled_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  }
  constexpr VkPipelineStageFlags2 depthStages =
      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
  imageBarrier(commands, depth_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
               depthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, depthStages,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

  // The sky color is linear; the attachment stores sRGB, so clearing with it shows the same color as haze.
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.clearValue.color = {{scene.skyColor.r, scene.skyColor.g, scene.skyColor.b, 1.0f}};
  if (multisampled_.image) {
    color.imageView = multisampled_.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    color.resolveImageView = resolved_.view;
    color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  } else {
    color.imageView = resolved_.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  }
  VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  depth.imageView = depth_.view;
  depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
  depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  depth.clearValue.depthStencil = {1.0f, 0};

  VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
  rendering.renderArea = {{0, 0}, size_};
  rendering.layerCount = 1;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &color;
  rendering.pDepthAttachment = &depth;
  vkCmdBeginRendering(commands, &rendering);

  VkViewport viewport{0.0f, 0.0f, static_cast<float>(size_.width), static_cast<float>(size_.height), 0.0f, 1.0f};
  VkRect2D scissor{{0, 0}, size_};
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &scissor);

  if (!scene.boxes.empty()) {
    float aspect = static_cast<float>(size_.width) / static_cast<float>(std::max(1u, size_.height));
    glm::mat4 view = glm::lookAt(scene.camera.position, scene.camera.target, glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 projection = glm::perspective(scene.camera.verticalFov, aspect, scene.camera.nearPlane, scene.camera.farPlane);
    projection[1][1] *= -1.0f;  // Vulkan's y axis points down
    glm::mat4 viewProjection = projection * view;

    PushConstants push{};
    for (int c = 0; c < 4; ++c) push.viewProjection[c] = viewProjection[c];
    push.sunDirection = glm::vec4(glm::normalize(scene.sunDirection), 0.0f);
    push.cameraPosition = glm::vec4(scene.camera.position, 1.0f);
    push.skyColor = glm::vec4(scene.skyColor, 1.0f);

    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    VkBuffer vertexBuffers[] = {cubeVertices_.buffer, instances.buffer};
    VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(commands, 0, 2, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(commands, cubeIndices_.buffer, 0, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(commands, kCubeIndexCount, static_cast<std::uint32_t>(scene.boxes.size()), 0, 0, 0);
  }
  vkCmdEndRendering(commands);

  if (overlay) {
    imageBarrier(commands, resolved_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo picture{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    picture.imageView = resolved_.view;
    picture.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    picture.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    picture.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo overlayRendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    overlayRendering.renderArea = {{0, 0}, size_};
    overlayRendering.layerCount = 1;
    overlayRendering.colorAttachmentCount = 1;
    overlayRendering.pColorAttachments = &picture;
    vkCmdBeginRendering(commands, &overlayRendering);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    overlay(commands);
    vkCmdEndRendering(commands);
  }

  imageBarrier(commands, resolved_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
}

Pixels Renderer::capture(const Scene& scene, const Overlay& overlay) {
  VkDeviceSize bytes = VkDeviceSize{size_.width} * size_.height * 4;
  GpuBuffer readback = createBuffer(gpu_, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    record(commands, 0, scene, overlay);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {size_.width, size_.height, 1};
    vkCmdCopyImageToBuffer(commands, resolved_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
  });
  vmaInvalidateAllocation(gpu_.allocator(), readback.allocation, 0, VK_WHOLE_SIZE);

  Pixels pixels{size_.width, size_.height, std::vector<std::uint8_t>(bytes)};
  std::memcpy(pixels.rgba.data(), readback.mapped, bytes);
  if (colorFormat_ == VK_FORMAT_B8G8R8A8_SRGB || colorFormat_ == VK_FORMAT_B8G8R8A8_UNORM) {
    for (std::size_t i = 0; i < pixels.rgba.size(); i += 4) std::swap(pixels.rgba[i], pixels.rgba[i + 2]);
  }
  destroyBuffer(gpu_, readback);
  return pixels;
}

void Renderer::drawAndWait(const Scene& scene, const Overlay& overlay) {
  gpu_.submitAndWait([&](VkCommandBuffer commands) { record(commands, 0, scene, overlay); });
}

}  // namespace archipelago::render
