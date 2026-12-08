#include "render/renderer.hpp"

#include "render/shader_code.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>


namespace archipelago::render {
namespace {

using Vertex = Mesh::Vertex;

struct Instance {
  glm::vec4 transform[4];  // columns
  glm::vec4 color;         // alpha: 0 checkered, 1 plain, 2 glowing
};

// Matches Frame in the shaders.
struct FrameData {
  struct Light {
    glm::vec4 positionRadius;
    glm::vec4 color;
  };
  glm::vec4 viewProjection[4];  // columns
  glm::vec4 inverseViewProjection[4];
  glm::vec4 sunDirection;
  glm::vec4 sunColor;
  glm::vec4 ambientAbove;
  glm::vec4 ambientBelow;
  glm::vec4 cameraPosition;  // w: where haze starts
  glm::vec4 skyColor;        // w: haze range
  glm::vec4 lightCount;
  Light lights[Scene::kMaxLights];
};

struct SkyPushConstants {
  glm::vec4 settings;  // x: stars on; y: a pixel's height in radians
};

float surfaceCode(Surface surface) {
  switch (surface) {
    case Surface::Checkered: return 0.0f;
    case Surface::Glowing: return 2.0f;
    default: return 1.0f;
  }
}

Instance instanceOf(const glm::mat4& transform, glm::vec3 color, Surface surface) {
  Instance instance;
  for (int c = 0; c < 4; ++c) instance.transform[c] = transform[c];
  instance.color = glm::vec4(color, surfaceCode(surface));
  return instance;
}

// A unit cube centered on the origin. Each face has its own corners so its normal is flat, and
// lists them counter-clockwise as seen from outside.
std::shared_ptr<const Mesh> buildCube() {
  auto cube = std::make_shared<Mesh>();
  std::vector<Vertex>& vertices = cube->vertices;
  std::vector<std::uint32_t>& indices = cube->indices;
  struct Face {
    glm::vec3 normal, u, v;  // u × v = normal
  };
  constexpr Face faces[] = {
      {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
      {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},  {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
      {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},   {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
  };
  for (const Face& face : faces) {
    auto base = static_cast<std::uint32_t>(vertices.size());
    for (glm::vec2 corner : {glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, 1)}) {
      vertices.push_back({(face.normal + face.u * corner.x + face.v * corner.y) * 0.5f, face.normal});
    }
    for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(base + i);
  }
  return cube;
}

void flush(Gpu& gpu, const GpuBuffer& buffer) { vmaFlushAllocation(gpu.allocator(), buffer.allocation, 0, VK_WHOLE_SIZE); }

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

  cube_ = buildCube();
  createFrameData();
  createLitPipeline(shaderCode("lit"));
  createSkyPipeline(shaderCode("sky"));
  createTargets();
}

Renderer::~Renderer() {
  vkDeviceWaitIdle(gpu_.device());
  destroyTargets();
  for (GpuBuffer& buffer : instances_) destroyBuffer(gpu_, buffer);
  for (GpuBuffer& buffer : frameData_) destroyBuffer(gpu_, buffer);
  for (auto& [key, mesh] : meshes_) {
    destroyBuffer(gpu_, mesh.vertices);
    destroyBuffer(gpu_, mesh.indices);
  }
  for (Retired& old : retired_) {
    destroyBuffer(gpu_, old.mesh.vertices);
    destroyBuffer(gpu_, old.mesh.indices);
  }
  VkDevice device = gpu_.device();
  for (VkPipeline pipeline : {litPipeline_, skyPipeline_}) {
    if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
  }
  for (VkPipelineLayout layout : {litLayout_, skyLayout_}) {
    if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
  }
  if (descriptorPool_) vkDestroyDescriptorPool(device, descriptorPool_, nullptr);
  if (frameLayout_) vkDestroyDescriptorSetLayout(device, frameLayout_, nullptr);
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

void Renderer::reloadShader(std::string_view name, std::span<const std::uint32_t> spirv) {
  if (mode_ == Mode::InterfaceOnly) return;
  vkDeviceWaitIdle(gpu_.device());
  if (name == "lit") {
    vkDestroyPipeline(gpu_.device(), litPipeline_, nullptr);
    litPipeline_ = createPipeline(spirv, litLayout_, true);
  } else if (name == "sky") {
    vkDestroyPipeline(gpu_.device(), skyPipeline_, nullptr);
    skyPipeline_ = createPipeline(spirv, skyLayout_, false);
  }
}

void Renderer::createFrameData() {
  VkDevice device = gpu_.device();
  VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                       nullptr};
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 1;
  layoutInfo.pBindings = &binding;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &frameLayout_), "Creating the frame data layout");

  VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = kFramesInFlight;
  poolInfo.poolSizeCount = 1;
  poolInfo.pPoolSizes = &poolSize;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_), "Creating the frame data pool");

  std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
  layouts.fill(frameLayout_);
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = descriptorPool_;
  allocateInfo.descriptorSetCount = kFramesInFlight;
  allocateInfo.pSetLayouts = layouts.data();
  check(vkAllocateDescriptorSets(device, &allocateInfo, frameSets_.data()), "Allocating the frame data");

  for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
    frameData_[i] = createBuffer(gpu_, sizeof(FrameData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    VkDescriptorBufferInfo bufferInfo{frameData_[i].buffer, 0, sizeof(FrameData)};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = frameSets_[i];
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  }
}

void Renderer::createLitPipeline(std::span<const std::uint32_t> spirv) {
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &frameLayout_;
  check(vkCreatePipelineLayout(gpu_.device(), &layoutInfo, nullptr, &litLayout_), "Creating the lit pipeline layout");
  litPipeline_ = createPipeline(spirv, litLayout_, true);
}

void Renderer::createSkyPipeline(std::span<const std::uint32_t> spirv) {
  VkPushConstantRange pushRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SkyPushConstants)};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &frameLayout_;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &pushRange;
  check(vkCreatePipelineLayout(gpu_.device(), &layoutInfo, nullptr, &skyLayout_), "Creating the sky pipeline layout");
  skyPipeline_ = createPipeline(spirv, skyLayout_, false);
}

// The scene pipeline draws instanced meshes with depth; the sky pipeline draws one screen-covering
// triangle behind everything, from no vertex data.
VkPipeline Renderer::createPipeline(std::span<const std::uint32_t> spirv, VkPipelineLayout layout, bool scene) {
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
  if (scene) {
    vertexInput.vertexBindingDescriptionCount = 2;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = 7;
    vertexInput.pVertexAttributeDescriptions = attributes;
  }

  VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rasterization.polygonMode = VK_POLYGON_MODE_FILL;
  rasterization.cullMode = scene ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
  rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rasterization.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = samples_;

  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = VK_TRUE;
  depth.depthWriteEnable = scene ? VK_TRUE : VK_FALSE;
  depth.depthCompareOp = scene ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_LESS_OR_EQUAL;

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
  info.layout = layout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "Creating a pipeline");
  vkDestroyShaderModule(device, module, nullptr);
  return pipeline;
}

Renderer::GpuMesh Renderer::upload(const Mesh& mesh) {
  GpuMesh copy;
  VkDeviceSize vertexBytes = std::max<std::size_t>(mesh.vertices.size(), 1) * sizeof(Vertex);
  VkDeviceSize indexBytes = std::max<std::size_t>(mesh.indices.size(), 1) * sizeof(std::uint32_t);
  copy.vertices = createBuffer(gpu_, vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  copy.indices = createBuffer(gpu_, indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  if (!mesh.vertices.empty()) std::memcpy(copy.vertices.mapped, mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex));
  if (!mesh.indices.empty()) std::memcpy(copy.indices.mapped, mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
  flush(gpu_, copy.vertices);
  flush(gpu_, copy.indices);
  copy.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
  return copy;
}

const Renderer::GpuMesh& Renderer::gpuMesh(const std::shared_ptr<const Mesh>& mesh) {
  auto found = meshes_.find(mesh.get());
  // A mesh at the same address as one that's gone is a different mesh.
  if (found != meshes_.end() && found->second.mesh.lock() != mesh) {
    retired_.push_back({std::move(found->second), recordings_});
    meshes_.erase(found);
    found = meshes_.end();
  }
  if (found == meshes_.end()) {
    GpuMesh copy = upload(*mesh);
    copy.mesh = mesh;
    found = meshes_.emplace(mesh.get(), std::move(copy)).first;
  }
  return found->second;
}

// Meshes that no longer exist give up their GPU copies, once no frame in flight can still be drawing them.
void Renderer::retireMeshes() {
  for (auto it = meshes_.begin(); it != meshes_.end();) {
    if (it->second.mesh.expired()) {
      retired_.push_back({std::move(it->second), recordings_});
      it = meshes_.erase(it);
    } else {
      ++it;
    }
  }
  std::erase_if(retired_, [&](Retired& old) {
    if (recordings_ - old.at <= kFramesInFlight) return false;
    destroyBuffer(gpu_, old.mesh.vertices);
    destroyBuffer(gpu_, old.mesh.indices);
    return true;
  });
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
  ++recordings_;
  retireMeshes();

  // This frame's instances, grouped by mesh: the boxes first, then each mesh's models together.
  struct Batch {
    const GpuMesh* mesh;
    std::uint32_t first;
    std::uint32_t count;
  };
  std::vector<Batch> batches;
  std::vector<Instance> instanceList;
  instanceList.reserve(scene.boxes.size() + scene.models.size());
  if (!scene.boxes.empty()) {
    batches.push_back({&gpuMesh(cube_), 0, static_cast<std::uint32_t>(scene.boxes.size())});
    for (const Box& box : scene.boxes) instanceList.push_back(instanceOf(box.transform, box.color, box.surface));
  }
  std::vector<const Model*> models;
  models.reserve(scene.models.size());
  for (const Model& model : scene.models) {
    if (model.mesh && !model.mesh->indices.empty()) models.push_back(&model);
  }
  std::ranges::stable_sort(models, {}, [](const Model* model) { return model->mesh.get(); });
  for (std::size_t i = 0; i < models.size();) {
    std::size_t end = i;
    while (end < models.size() && models[end]->mesh == models[i]->mesh) ++end;
    batches.push_back({&gpuMesh(models[i]->mesh), static_cast<std::uint32_t>(instanceList.size()), static_cast<std::uint32_t>(end - i)});
    for (; i < end; ++i) instanceList.push_back(instanceOf(models[i]->transform, models[i]->color, models[i]->surface));
  }

  // Growing the buffer when the scene outgrows it.
  GpuBuffer& instances = instances_[frame % kFramesInFlight];
  VkDeviceSize needed = std::max<std::size_t>(instanceList.size(), 1) * sizeof(Instance);
  if (instances.size < needed) {
    destroyBuffer(gpu_, instances);
    instances = createBuffer(gpu_, std::max(needed, VkDeviceSize{64} * sizeof(Instance)) * 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  }
  if (!instanceList.empty()) std::memcpy(instances.mapped, instanceList.data(), instanceList.size() * sizeof(Instance));
  flush(gpu_, instances);

  // This frame's camera and lights.
  float aspect = static_cast<float>(size_.width) / static_cast<float>(std::max(1u, size_.height));
  glm::mat4 view = glm::lookAt(scene.camera.position, scene.camera.target, scene.camera.up);
  glm::mat4 projection = glm::perspective(scene.camera.verticalFov, aspect, scene.camera.nearPlane, scene.camera.farPlane);
  projection[1][1] *= -1.0f;  // Vulkan's y axis points down
  glm::mat4 viewProjection = projection * view;
  glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
  FrameData data{};
  for (int c = 0; c < 4; ++c) {
    data.viewProjection[c] = viewProjection[c];
    data.inverseViewProjection[c] = inverseViewProjection[c];
  }
  data.sunDirection = glm::vec4(glm::normalize(scene.sunDirection), 0.0f);
  data.sunColor = glm::vec4(scene.sunColor, 0.0f);
  data.ambientAbove = glm::vec4(scene.ambientAbove, 0.0f);
  data.ambientBelow = glm::vec4(scene.ambientBelow, 0.0f);
  data.cameraPosition = glm::vec4(scene.camera.position, scene.hazeStart);
  data.skyColor = glm::vec4(scene.skyColor, std::max(scene.hazeRange, 0.0f));
  std::size_t lightCount = std::min(scene.lights.size(), Scene::kMaxLights);
  data.lightCount = glm::vec4(static_cast<float>(lightCount), 0.0f, 0.0f, 0.0f);
  for (std::size_t i = 0; i < lightCount; ++i) {
    const PointLight& light = scene.lights[i];
    data.lights[i] = {glm::vec4(light.position, std::max(light.radius, 1e-3f)), glm::vec4(light.color, 0.0f)};
  }
  GpuBuffer& frameData = frameData_[frame % kFramesInFlight];
  std::memcpy(frameData.mapped, &data, sizeof(data));
  flush(gpu_, frameData);
  VkDescriptorSet frameSet = frameSets_[frame % kFramesInFlight];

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

  if (!batches.empty()) {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, litPipeline_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 0, 1, &frameSet, 0, nullptr);
    for (const Batch& batch : batches) {
      VkBuffer vertexBuffers[] = {batch.mesh->vertices.buffer, instances.buffer};
      VkDeviceSize offsets[] = {0, 0};
      vkCmdBindVertexBuffers(commands, 0, 2, vertexBuffers, offsets);
      vkCmdBindIndexBuffer(commands, batch.mesh->indices.buffer, 0, VK_INDEX_TYPE_UINT32);
      vkCmdDrawIndexed(commands, batch.mesh->indexCount, batch.count, 0, 0, batch.first);
    }
  }

  // The sky last, so it's shaded only where nothing else was drawn.
  SkyPushConstants sky{glm::vec4(scene.stars ? 1.0f : 0.0f, scene.camera.verticalFov / static_cast<float>(std::max(1u, size_.height)), 0.0f, 0.0f)};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, skyLayout_, 0, 1, &frameSet, 0, nullptr);
  vkCmdPushConstants(commands, skyLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(sky), &sky);
  vkCmdDraw(commands, 3, 1, 0, 0);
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
