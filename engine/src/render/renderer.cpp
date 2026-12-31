#include "render/renderer.hpp"

#include "render/rock_noise.hpp"
#include "render/shader_code.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <stdexcept>
#include <tuple>


namespace archipelago::render {
namespace {

// An instance whose mesh doesn't bend.
constexpr std::uint32_t kNoPose = 0xFFFFFFFFu;
using Influence = Mesh::Influence;

using Vertex = Mesh::Vertex;

struct Instance {
  glm::vec4 transform[4];  // columns
  glm::vec4 color;         // alpha: 0 checkered, 1 plain, 2 glowing
  glm::uvec4 pose{kNoPose, 0, 0, 0};  // x: where its bone matrices start in the frame's poses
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
  glm::vec4 shadowMatrix[4];  // columns
  glm::vec4 shadowSettings;
  glm::vec4 skySettings;  // x: 1 with an atmosphere
  glm::vec4 starRotation[3];  // columns
  glm::vec4 cloudShade;     // w: the cloud bases' height, below 0 when clouds cast no shadows
  glm::vec4 cloudShadeSun;
};

constexpr VkFormat kShadowFormat = VK_FORMAT_D32_SFLOAT;

// Things up to this far toward the sun beyond the shadow area still cast shadows into it.
constexpr float kCasterReach = 1000.0f;

glm::mat4 shadowMatrixFor(const Renderer::ShadowArea& area) {
  glm::mat4 view = glm::lookAt(area.center + area.toSun * (area.halfSize + kCasterReach), area.center, area.up);
  glm::mat4 projection = glm::ortho(-area.halfSize, area.halfSize, -area.halfSize, area.halfSize, 0.0f,
                                    2.0f * area.halfSize + kCasterReach);
  projection[1][1] *= -1.0f;  // as the scene's, so triangles face the same way in both
  return projection * view;
}

struct SkyPushConstants {
  glm::vec4 settings;  // x: stars on; y: a pixel's height in radians
};

// Matches MaterialConstants in the lit shader: what a material says beyond its pictures.
struct MaterialConstants {
  glm::vec4 surface;   // x: roughness; y: metalness; z: height, meters; w: how far it soaks up water
  glm::vec4 settings;  // x: 1 when cut out; y: 1 with a normal map; z: uv units the pictures repeat over; w: 1 when varied
  glm::vec4 overlay;   // xy: the overlay's corner in uv; z: its size, 0 for none; w: its relief, meters
};

MaterialConstants constantsOf(const Material& material) {
  return {glm::vec4(material.roughness, material.metalness, material.height, material.soak),
          glm::vec4(material.cutout ? 1.0f : 0.0f, material.normal ? 1.0f : 0.0f, material.pictureSize, material.varied ? 1.0f : 0.0f),
          glm::vec4(material.overlayCorner, material.overlay ? material.overlaySize : 0.0f, material.overlayRelief)};
}

constexpr std::uint32_t kMaterialsPerPool = 64;
constexpr std::uint32_t kMaterialPictures = 4;

// What a pass's query counts, in this order: the vertex shader's runs, the pixel shader's, then
// the compute shaders'.
constexpr VkQueryPipelineStatisticFlags kShaderRuns = VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT |
                                                      VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT |
                                                      VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT;

// A picture of one texel, for what a material leaves out.
std::shared_ptr<const Texture> onePixel(glm::u8vec4 rgba, bool color) {
  auto texture = std::make_shared<Texture>();
  texture->width = 1;
  texture->height = 1;
  texture->rgba = {rgba.r, rgba.g, rgba.b, rgba.a};
  texture->color = color;
  return texture;
}

std::uint32_t mipLevels(std::uint32_t width, std::uint32_t height) {
  std::uint32_t levels = 1;
  while ((std::max(width, height) >> levels) > 0) ++levels;
  return levels;
}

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

float surfaceCode(Surface surface) {
  switch (surface) {
    case Surface::Checkered: return 0.0f;
    case Surface::Glowing: return 2.0f;
    case Surface::Rock: return 3.0f;
    default: return 1.0f;
  }
}

Instance instanceOf(const glm::mat4& transform, glm::vec3 color, Surface surface, std::uint32_t pose = kNoPose) {
  Instance instance;
  instance.pose.x = pose;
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

Renderer::ShadowArea Renderer::shadowArea(const Scene& scene, float aspect) {
  const Camera& camera = scene.camera;
  glm::vec3 forward = glm::normalize(camera.target - camera.position);
  float distance = scene.shadowDistance;
  float halfHeight = distance * std::tan(camera.verticalFov * 0.5f);
  float halfWidth = halfHeight * aspect;
  // A ball around the part of the view within the shadow distance: its middle halfway along,
  // reaching the far corners. The square holds the ball from any direction.
  glm::vec3 center = camera.position + forward * (distance * 0.5f);
  ShadowArea area;
  area.halfSize = std::sqrt(distance * distance * 0.25f + halfWidth * halfWidth + halfHeight * halfHeight);
  area.texel = 2.0f * area.halfSize / static_cast<float>(kShadowMapSize);
  area.toSun = glm::normalize(scene.sunDirection);
  glm::vec3 helper = std::abs(area.toSun.y) < 0.95f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
  area.right = glm::normalize(glm::cross(helper, area.toSun));
  area.up = glm::cross(area.toSun, area.right);
  // Its middle moves across the sunlight only in whole texels, so shadows don't crawl as the camera moves.
  float across = std::floor(glm::dot(center, area.right) / area.texel) * area.texel;
  float upward = std::floor(glm::dot(center, area.up) / area.texel) * area.texel;
  area.center = area.right * across + area.up * upward + area.toSun * glm::dot(center, area.toSun);
  return area;
}

Renderer::Renderer(Gpu& gpu, VkFormat colorFormat, VkExtent2D size, Mode mode)
    : gpu_(gpu), mode_(mode), colorFormat_(colorFormat), size_(size) {
  if (mode_ == Mode::InterfaceOnly) {
    createTargets();
    return;
  }
  VkPhysicalDeviceProperties properties;
  vkGetPhysicalDeviceProperties(gpu_.physicalDevice(), &properties);
  VkSampleCountFlags supported = properties.limits.framebufferColorSampleCounts & properties.limits.framebufferDepthSampleCounts;
  antiAliasedSamples_ = (supported & VK_SAMPLE_COUNT_4_BIT) ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;
  samples_ = antiAliasedSamples_;

  cube_ = buildCube();
  auto plain = std::make_shared<Material>();
  plain->color = onePixel({255, 255, 255, 255}, true);
  plain_ = plain;
  createShadowMap();
  createRockNoise();
  atmosphere_ = std::make_unique<Atmosphere>(gpu_);
  finish_ = std::make_unique<Finish>(gpu_, colorFormat_, atmosphere_->lighting());
  createFrameData();
  water_ = std::make_unique<WaterRenderer>(gpu_, frameLayout_, WaterRenderer::Target{hdrFormat_, depthFormat_, samples_});
  water_->shore().attach(frameSets_);
  createMaterials();
  createLitPipelines(shaderCode("lit"));
  createSkyPipeline(shaderCode("sky"));
  createTargets();
  if (gpu_.countsShaderRuns()) {
    VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
    // One for each pass, and one more for the clouds' shadow picture, counted with the shadows.
    queryInfo.queryCount = static_cast<std::uint32_t>(Work{}.passes.size() + 1);
    queryInfo.pipelineStatistics = kShaderRuns;
    check(vkCreateQueryPool(gpu_.device(), &queryInfo, nullptr, &workQueries_), "Creating the work queries");
  }
  std::uint32_t familyCount = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu_.physicalDevice(), &familyCount, nullptr);
  std::vector<VkQueueFamilyProperties> families(familyCount);
  vkGetPhysicalDeviceQueueFamilyProperties(gpu_.physicalDevice(), &familyCount, families.data());
  std::uint32_t validBits = families[gpu_.queueFamily()].timestampValidBits;
  if (validBits > 0) {
    nanosecondsPerTick_ = properties.limits.timestampPeriod;
    timestampMask_ = validBits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << validBits) - 1;
    VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = static_cast<std::uint32_t>(kStages.size() + 1);
    check(vkCreateQueryPool(gpu_.device(), &queryInfo, nullptr, &stageQueries_), "Creating the stage timers");
  }
}

Renderer::~Renderer() {
  vkDeviceWaitIdle(gpu_.device());
  destroyTargets();
  for (GpuBuffer& buffer : instances_) destroyBuffer(gpu_, buffer);
  for (GpuBuffer& buffer : frameData_) destroyBuffer(gpu_, buffer);
  for (auto& [key, mesh] : meshes_) destroyBuffer(gpu_, mesh.buffer);
  destroyBuffer(gpu_, zeros_);
  destroyBuffer(gpu_, white_);
  for (GpuBuffer& buffer : poses_) destroyBuffer(gpu_, buffer);
  for (auto& [key, texture] : textures_) destroyImage(gpu_, texture.image);
  for (Retired& old : retired_) {
    old.set = VK_NULL_HANDLE;  // freed with its pool, below
    release(old);
  }
  VkDevice device = gpu_.device();
  if (workQueries_) vkDestroyQueryPool(device, workQueries_, nullptr);
  if (stageQueries_) vkDestroyQueryPool(device, stageQueries_, nullptr);
  destroyImage(gpu_, shadowMap_);
  destroyImage(gpu_, rockNoise_);
  clouds_.reset();
  water_.reset();
  finish_.reset();
  atmosphere_.reset();
  for (VkSampler sampler : {shadowSampler_, rockSampler_, materialSampler_}) {
    if (sampler) vkDestroySampler(device, sampler, nullptr);
  }
  destroyLitPipelines();
  if (skyPipeline_) vkDestroyPipeline(device, skyPipeline_, nullptr);
  for (VkPipelineLayout layout : {litLayout_, skyLayout_}) {
    if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
  }
  for (VkDescriptorPool pool : materialPools_) vkDestroyDescriptorPool(device, pool, nullptr);
  if (descriptorPool_) vkDestroyDescriptorPool(device, descriptorPool_, nullptr);
  for (VkDescriptorSetLayout layout : {frameLayout_, materialLayout_}) {
    if (layout) vkDestroyDescriptorSetLayout(device, layout, nullptr);
  }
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
    multisampled_ = createImage(gpu_, hdrFormat_, size_, samples_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                                VK_IMAGE_ASPECT_COLOR_BIT);
  }
  hdr_ = createImage(gpu_, hdrFormat_, size_, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
  finish_->setPicture(hdr_.view);
  resolved_ = createImage(gpu_, colorFormat_, size_, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
  // With one sample a pixel the clouds read the depth itself; multisampled, a one-sample copy of it.
  depth_ = createImage(gpu_, depthFormat_, size_, samples_,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                           (samples_ == VK_SAMPLE_COUNT_1_BIT ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT),
                       VK_IMAGE_ASPECT_DEPTH_BIT);
}

void Renderer::destroyTargets() {
  destroyImage(gpu_, multisampled_);
  destroyImage(gpu_, hdr_);
  destroyImage(gpu_, resolved_);
  destroyImage(gpu_, depth_);
  destroyImage(gpu_, depthResolved_);
}

void Renderer::setAntiAliasing(bool on) {
  VkSampleCountFlagBits wanted = on ? antiAliasedSamples_ : VK_SAMPLE_COUNT_1_BIT;
  if (mode_ == Mode::InterfaceOnly || wanted == samples_) return;
  vkDeviceWaitIdle(gpu_.device());
  samples_ = wanted;
  destroyTargets();
  createTargets();
  reloadShader("lit", shaderCode("lit"));
  reloadShader("sky", shaderCode("sky"));
  water_->setSamples(samples_);
}

void Renderer::reloadShader(std::string_view name, std::span<const std::uint32_t> spirv) {
  if (mode_ == Mode::InterfaceOnly) return;
  vkDeviceWaitIdle(gpu_.device());
  if (name == "lit") {
    destroyLitPipelines();
    litPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::Lit);
    litCutoutPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::LitCutout);
    shadowPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::Shadow);
    shadowCutoutPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::ShadowCutout);
  } else if (name == "sky") {
    vkDestroyPipeline(gpu_.device(), skyPipeline_, nullptr);
    skyPipeline_ = createPipeline(spirv, skyLayout_, PipelineKind::Sky);
  } else if (name == "atmosphere") {
    atmosphere_->reloadShader(spirv);
  } else if (name == "finish") {
    finish_->reloadShader(spirv);
  } else if (name == "water") {
    water_->reloadShader(spirv);
  } else if (name == "waves") {
    water_->reloadWaves(spirv);
  } else if (name == "clouds") {
    if (clouds_) clouds_->reloadShader(spirv);
  } else if (name == "shore") {
    water_->shore().reloadShader(spirv);
  }
}

void Renderer::createFrameData() {
  VkDevice device = gpu_.device();
  VkDescriptorSetLayoutBinding bindings[] = {
      {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
      {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      // The shore's (Shore::kFirstBinding): its data, then its five pictures.
      {7, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {11, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {12, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {13, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},  // the clouds' shadows
  };
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 8 + Shore::kBindings;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &frameLayout_), "Creating the frame data layout");

  VkDescriptorPoolSize poolSizes[] = {
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight * 2},
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight * (5 + Shore::kBindings - 1)},
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramesInFlight * 2},
  };
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = kFramesInFlight;
  poolInfo.poolSizeCount = 3;
  poolInfo.pPoolSizes = poolSizes;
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
    VkDescriptorImageInfo imageInfo{shadowSampler_, shadowMap_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo rockInfo{rockSampler_, rockNoise_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    poses_[i] = createBuffer(gpu_, 64 * sizeof(glm::mat4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    VkDescriptorBufferInfo posesInfo{poses_[i].buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet writes[4]{{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                   {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    writes[0].dstSet = frameSets_[i];
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &bufferInfo;
    writes[1].dstSet = frameSets_[i];
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &imageInfo;
    writes[2].dstSet = frameSets_[i];
    writes[2].dstBinding = 2;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo = &rockInfo;
    writes[3].dstSet = frameSets_[i];
    writes[3].dstBinding = 3;
    writes[3].descriptorCount = 1;
    writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[3].pBufferInfo = &posesInfo;
    vkUpdateDescriptorSets(device, 4, writes, 0, nullptr);
    // The atmosphere's pictures and the frame's light, which every frame shares.
    VkDescriptorImageInfo transmittanceInfo{atmosphere_->sampler(), atmosphere_->transmittance(), VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo skyViewInfo{atmosphere_->sampler(), atmosphere_->skyView(), VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo lightingInfo{atmosphere_->lighting().buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet airWrites[3] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSets_[i], 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &transmittanceInfo,
         nullptr, nullptr},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSets_[i], 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &skyViewInfo,
         nullptr, nullptr},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSets_[i], 6, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &lightingInfo,
         nullptr},
    };
    vkUpdateDescriptorSets(device, 3, airWrites, 0, nullptr);
  }
}

// The shadow map starts out ready to be read, so frames without shadows can leave it alone.
void Renderer::createShadowMap() {
  shadowMap_ = createImage(gpu_, kShadowFormat, {kShadowMapSize, kShadowMapSize}, VK_SAMPLE_COUNT_1_BIT,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
  samplerInfo.compareEnable = VK_TRUE;
  samplerInfo.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
  check(vkCreateSampler(gpu_.device(), &samplerInfo, nullptr, &shadowSampler_), "Creating the shadow sampler");
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    imageBarrier(commands, shadowMap_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  });
}

void Renderer::createRockNoise() {
  std::vector<std::int8_t> texels = makeRockNoise();
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_3D;
  info.format = VK_FORMAT_R8G8B8A8_SNORM;
  info.extent = {kRockNoiseSize, kRockNoiseSize, kRockNoiseSize};
  info.mipLevels = kRockNoiseLevels;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  check(vmaCreateImage(gpu_.allocator(), &info, &allocation, &rockNoise_.image, &rockNoise_.allocation, nullptr), "Creating the rock noise");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = rockNoise_.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
  viewInfo.format = info.format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kRockNoiseLevels, 0, 1};
  check(vkCreateImageView(gpu_.device(), &viewInfo, nullptr, &rockNoise_.view), "Creating the rock noise's view");

  VkDeviceSize bytes = texels.size();
  GpuBuffer staging = createBuffer(gpu_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(staging.mapped, texels.data(), bytes);
  flush(gpu_, staging);
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    imageBarrier(commands, rockNoise_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize offset = 0;
    for (std::uint32_t level = 0, n = kRockNoiseSize; level < kRockNoiseLevels; ++level, n /= 2) {
      VkBufferImageCopy region{};
      region.bufferOffset = offset;
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
      region.imageExtent = {n, n, n};
      regions.push_back(region);
      offset += VkDeviceSize{n} * n * n * 4;
    }
    vkCmdCopyBufferToImage(commands, staging.buffer, rockNoise_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<std::uint32_t>(regions.size()), regions.data());
    imageBarrier(commands, rockNoise_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  });
  destroyBuffer(gpu_, staging);

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
  check(vkCreateSampler(gpu_.device(), &samplerInfo, nullptr, &rockSampler_), "Creating the rock noise's sampler");
}

// Each material's pictures are a descriptor set of their own: color, normal map, surface and overlay.
void Renderer::createMaterials() {
  VkDescriptorSetLayoutBinding bindings[kMaterialPictures];
  for (std::uint32_t i = 0; i < kMaterialPictures; ++i) {
    bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  }
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = kMaterialPictures;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(gpu_.device(), &layoutInfo, nullptr, &materialLayout_), "Creating the material layout");

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.anisotropyEnable = gpu_.anisotropy() > 1.0f ? VK_TRUE : VK_FALSE;
  samplerInfo.maxAnisotropy = gpu_.anisotropy();
  samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
  check(vkCreateSampler(gpu_.device(), &samplerInfo, nullptr, &materialSampler_), "Creating the material sampler");
}

void Renderer::createLitPipelines(std::span<const std::uint32_t> spirv) {
  VkDescriptorSetLayout setLayouts[] = {frameLayout_, materialLayout_};
  VkPushConstantRange pushRange{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(MaterialConstants)};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 2;
  layoutInfo.pSetLayouts = setLayouts;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &pushRange;
  check(vkCreatePipelineLayout(gpu_.device(), &layoutInfo, nullptr, &litLayout_), "Creating the lit pipeline layout");
  litPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::Lit);
  litCutoutPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::LitCutout);
  shadowPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::Shadow);
  shadowCutoutPipeline_ = createPipeline(spirv, litLayout_, PipelineKind::ShadowCutout);
}

void Renderer::destroyLitPipelines() {
  for (VkPipeline* pipeline : {&litPipeline_, &litCutoutPipeline_, &shadowPipeline_, &shadowCutoutPipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
}

void Renderer::createSkyPipeline(std::span<const std::uint32_t> spirv) {
  VkPushConstantRange pushRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SkyPushConstants)};
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &frameLayout_;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &pushRange;
  check(vkCreatePipelineLayout(gpu_.device(), &layoutInfo, nullptr, &skyLayout_), "Creating the sky pipeline layout");
  skyPipeline_ = createPipeline(spirv, skyLayout_, PipelineKind::Sky);
}

// The lit pipeline draws instanced meshes with depth; the shadow pipeline draws the same into the
// shadow map, depth only; the sky pipeline draws one screen-covering triangle behind everything,
// from no vertex data. Their cut-out versions leave out the parts of a surface its color picture
// makes transparent: the shadow one by discarding them, the lit one by covering only some of a
// pixel's samples at the edges, which smooths them like any other edge.
VkPipeline Renderer::createPipeline(std::span<const std::uint32_t> spirv, VkPipelineLayout layout, PipelineKind kind) {
  bool scene = kind != PipelineKind::Sky;
  bool shadow = kind == PipelineKind::Shadow || kind == PipelineKind::ShadowCutout;
  bool cutout = kind == PipelineKind::LitCutout || kind == PipelineKind::ShadowCutout;
  VkDevice device = gpu_.device();

  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = spirv.size_bytes();
  moduleInfo.pCode = spirv.data();
  VkShaderModule module;
  check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading shaders");

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module,
               shadow ? "shadowVertex" : "vertexMain", nullptr};
  stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module,
               shadow ? "shadowFragment" : "fragmentMain", nullptr};

  VkVertexInputBindingDescription bindings[] = {
      {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
      {1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE},
      {2, sizeof(Influence), VK_VERTEX_INPUT_RATE_VERTEX},
      {3, sizeof(glm::u8vec4), VK_VERTEX_INPUT_RATE_VERTEX},
  };
  VkVertexInputAttributeDescription attributes[] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
      {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
      {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
      {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
      {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
      {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48},
      {7, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, color)},
      {8, 2, VK_FORMAT_R16G16B16A16_UINT, offsetof(Influence, bones)},
      {9, 2, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Influence, weights)},
      {10, 1, VK_FORMAT_R32_UINT, offsetof(Instance, pose)},
      {11, 3, VK_FORMAT_R8G8B8A8_UNORM, 0},
  };
  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  if (scene) {
    vertexInput.vertexBindingDescriptionCount = 4;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = 12;
    vertexInput.pVertexAttributeDescriptions = attributes;
  }

  VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rasterization.polygonMode = VK_POLYGON_MODE_FILL;
  // Shadows come from the sides facing away from the sun, so a surface lit by it never shadows itself.
  rasterization.cullMode = shadow ? VK_CULL_MODE_FRONT_BIT : scene ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
  rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rasterization.lineWidth = 1.0f;
  if (shadow) {
    rasterization.depthBiasEnable = VK_TRUE;
    rasterization.depthBiasConstantFactor = 1.0f;
    rasterization.depthBiasSlopeFactor = 1.5f;
  }

  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = shadow ? VK_SAMPLE_COUNT_1_BIT : samples_;
  multisample.alphaToCoverageEnable = cutout && !shadow ? VK_TRUE : VK_FALSE;

  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = VK_TRUE;
  depth.depthWriteEnable = scene ? VK_TRUE : VK_FALSE;
  // The scene's depth runs from 1 at the camera to 0 at the far plane (see the projection), so
  // nearer is greater; shadows keep their own, nearer being less.
  depth.depthCompareOp = shadow ? VK_COMPARE_OP_LESS : scene ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_GREATER_OR_EQUAL;

  VkPipelineColorBlendAttachmentState blendAttachment{};
  // A cut-out surface's alpha only says how much of the pixel it covers; the picture stays opaque.
  blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                   (cutout ? 0 : VK_COLOR_COMPONENT_A_BIT);
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &blendAttachment;

  VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamicStates;

  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = shadow ? 0 : 1;
  rendering.pColorAttachmentFormats = &hdrFormat_;
  rendering.depthAttachmentFormat = shadow ? kShadowFormat : depthFormat_;
  if (shadow) blend.attachmentCount = 0;

  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &rendering;
  info.stageCount = kind == PipelineKind::Shadow ? 1 : 2;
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
  std::size_t vertices = mesh.vertices.size();
  copy.bends = !mesh.influences.empty() && mesh.influences.size() == vertices;
  copy.colored = !mesh.colors.empty() && mesh.colors.size() == vertices;
  // Each part starts on a 16-byte boundary, enough for any part's reads.
  auto aligned = [](VkDeviceSize bytes) { return (bytes + 15) & ~VkDeviceSize{15}; };
  VkDeviceSize bytes = aligned(vertices * sizeof(Vertex));
  copy.influences = bytes;
  if (copy.bends) bytes += aligned(vertices * sizeof(Influence));
  copy.colors = bytes;
  if (copy.colored) bytes += aligned(vertices * sizeof(glm::u8vec4));
  copy.indices = bytes;
  bytes += std::max<std::size_t>(mesh.indices.size(), 1) * sizeof(std::uint32_t);
  copy.buffer = createBuffer(gpu_, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                             VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  auto* into = static_cast<std::byte*>(copy.buffer.mapped);
  if (vertices) std::memcpy(into, mesh.vertices.data(), vertices * sizeof(Vertex));
  if (copy.bends) std::memcpy(into + copy.influences, mesh.influences.data(), vertices * sizeof(Influence));
  if (copy.colored) std::memcpy(into + copy.colors, mesh.colors.data(), vertices * sizeof(glm::u8vec4));
  if (!mesh.indices.empty()) std::memcpy(into + copy.indices, mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
  flush(gpu_, copy.buffer);
  copy.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
  if (!copy.bends) holdDefaults(zeros_, vertices, sizeof(Influence), 0);
  if (!copy.colored) holdDefaults(white_, vertices, sizeof(glm::u8vec4), 255);
  uploads_.meshes += 1;
  uploads_.bytes += bytes;
  uploads_.buffersMade += 1;
  return copy;
}

void Renderer::holdDefaults(GpuBuffer& buffer, std::size_t vertices, std::size_t stride, int fill) {
  VkDeviceSize needed = std::max<std::size_t>(vertices, 1) * stride;
  if (buffer.size >= needed) return;
  // Frames in flight may still read the old one.
  if (buffer.buffer) retire({recordings_, {buffer}});
  buffer = createBuffer(gpu_, std::max(needed, VkDeviceSize{4096} * stride), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memset(buffer.mapped, fill, buffer.size);
  flush(gpu_, buffer);
}

void Renderer::retireMesh(GpuMesh& copy) { retire({recordings_, {copy.buffer}, {}, VK_NULL_HANDLE, VK_NULL_HANDLE, true}); }

// Records copying a texture to the GPU into `commands`, then making its smaller versions from it,
// each half the size of the one before. The copy's staging buffer is retired with this recording.
GpuImage Renderer::upload(VkCommandBuffer commands, const Texture& texture) {
  if (texture.width == 0 || texture.height == 0 || texture.rgba.size() != std::size_t{texture.width} * texture.height * 4) {
    throw std::runtime_error("A texture's pixels don't match its size");
  }
  std::uint32_t levels = mipLevels(texture.width, texture.height);
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = texture.color ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
  info.extent = {texture.width, texture.height, 1};
  info.mipLevels = levels;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  GpuImage image;
  check(vmaCreateImage(gpu_.allocator(), &info, &allocation, &image.image, &image.allocation, nullptr), "Creating a texture");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = image.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format = info.format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
  check(vkCreateImageView(gpu_.device(), &viewInfo, nullptr, &image.view), "Creating a texture's view");

  GpuBuffer staging = createBuffer(gpu_, texture.rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  std::memcpy(staging.mapped, texture.rgba.data(), texture.rgba.size());
  flush(gpu_, staging);

  constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
  levelBarrier(commands, image.image, 0, levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE,
               VK_ACCESS_2_NONE, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = info.extent;
  vkCmdCopyBufferToImage(commands, staging.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  auto width = static_cast<std::int32_t>(texture.width);
  auto height = static_cast<std::int32_t>(texture.height);
  for (std::uint32_t level = 1; level < levels; ++level) {
    levelBarrier(commands, image.image, level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, transfer,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
    blit.srcOffsets[1] = {width, height, 1};
    width = std::max(width / 2, 1);
    height = std::max(height / 2, 1);
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
    blit.dstOffsets[1] = {width, height, 1};
    vkCmdBlitImage(commands, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   VK_FILTER_LINEAR);
  }
  // Every level but the last was a blit's source by now.
  if (levels > 1) {
    levelBarrier(commands, image.image, 0, levels - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 transfer, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  }
  levelBarrier(commands, image.image, levels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, transfer,
               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  retire({recordings_, {staging}});
  return image;
}

namespace {

// Whether a mesh's copy is of this mesh, not of one gone from the same address.
bool sameMesh(const std::weak_ptr<const Mesh>& copied, const std::shared_ptr<const Mesh>& mesh) {
  return !copied.owner_before(mesh) && !mesh.owner_before(copied) && !copied.expired();
}

}  // namespace

const Renderer::GpuMesh& Renderer::gpuMesh(const std::shared_ptr<const Mesh>& mesh) {
  auto found = meshes_.find(mesh.get());
  if (found != meshes_.end() && !sameMesh(found->second.mesh, mesh)) {
    retireMesh(found->second);
    meshes_.erase(found);
    found = meshes_.end();
  }
  if (found == meshes_.end()) {
    GpuMesh copy = upload(*mesh);
    copy.mesh = mesh;
    found = meshes_.emplace(mesh.get(), std::move(copy)).first;
  }
  found->second.used = seconds_;
  return found->second;
}

void Renderer::prepare(const std::shared_ptr<const Mesh>& mesh) {
  if (!mesh || mode_ == Mode::InterfaceOnly) return;
  auto found = meshes_.find(mesh.get());
  if (found != meshes_.end() && sameMesh(found->second.mesh, mesh)) {
    found->second.used = seconds_;
    return;
  }
  if (askedSet_.insert(mesh.get()).second) asked_.push_back(mesh);
}

bool Renderer::ready(const std::shared_ptr<const Mesh>& mesh) const {
  auto found = meshes_.find(mesh.get());
  return found != meshes_.end() && sameMesh(found->second.mesh, mesh);
}

const Renderer::GpuTexture& Renderer::gpuTexture(VkCommandBuffer commands, const std::shared_ptr<const Texture>& texture) {
  auto found = textures_.find(texture.get());
  if (found != textures_.end() && found->second.texture.lock() != texture) {
    retire({recordings_, {}, found->second.image});
    textures_.erase(found);
    found = textures_.end();
  }
  if (found == textures_.end()) {
    GpuTexture copy{texture, upload(commands, *texture)};
    VmaAllocationInfo info;
    vmaGetAllocationInfo(gpu_.allocator(), copy.image.allocation, &info);
    copy.bytes = info.size;
    found = textures_.emplace(texture.get(), std::move(copy)).first;
  }
  return found->second;
}

const Renderer::GpuMaterial& Renderer::gpuMaterial(VkCommandBuffer commands, const std::shared_ptr<const Material>& material) {
  auto found = materials_.find(material.get());
  if (found != materials_.end() && found->second.material.lock() != material) {
    retire({recordings_, {}, {}, found->second.pool, found->second.set});
    materials_.erase(found);
    found = materials_.end();
  }
  if (found != materials_.end()) return found->second;

  // What the material leaves out is the plain material's: white, a flat normal, and a surface
  // fully open to the sky and flat, its roughness and metalness the material's own.
  static const std::shared_ptr<const Texture> flat = onePixel({128, 128, 255, 255}, false);
  static const std::shared_ptr<const Texture> white = onePixel({255, 255, 255, 255}, false);
  const std::shared_ptr<const Texture>* pictures[] = {material->color ? &material->color : &plain_->color,
                                                      material->normal ? &material->normal : &flat,
                                                      material->surface ? &material->surface : &white,
                                                      material->overlay ? &material->overlay : &white};
  VkDescriptorImageInfo images[kMaterialPictures];
  for (std::uint32_t i = 0; i < kMaterialPictures; ++i) images[i] = {materialSampler_, gpuTexture(commands, *pictures[i]).image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};

  GpuMaterial copy;
  copy.material = material;
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &materialLayout_;
  for (VkDescriptorPool pool : materialPools_) {
    allocateInfo.descriptorPool = pool;
    if (vkAllocateDescriptorSets(gpu_.device(), &allocateInfo, &copy.set) == VK_SUCCESS) {
      copy.pool = pool;
      break;
    }
  }
  if (!copy.set) {
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaterialsPerPool * kMaterialPictures};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = kMaterialsPerPool;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &size;
    check(vkCreateDescriptorPool(gpu_.device(), &poolInfo, nullptr, &copy.pool), "Creating a material pool");
    materialPools_.push_back(copy.pool);
    allocateInfo.descriptorPool = copy.pool;
    check(vkAllocateDescriptorSets(gpu_.device(), &allocateInfo, &copy.set), "Allocating a material");
  }
  VkWriteDescriptorSet writes[kMaterialPictures];
  for (std::uint32_t i = 0; i < kMaterialPictures; ++i) {
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[i].dstSet = copy.set;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[i].pImageInfo = &images[i];
  }
  vkUpdateDescriptorSets(gpu_.device(), kMaterialPictures, writes, 0, nullptr);
  return materials_.emplace(material.get(), copy).first->second;
}

void Renderer::retire(Retired resources) { retired_.push_back(std::move(resources)); }

void Renderer::release(Retired& resources) {
  if (resources.mesh) uploads_.buffersFreed += static_cast<std::uint32_t>(resources.buffers.size());
  for (GpuBuffer& buffer : resources.buffers) destroyBuffer(gpu_, buffer);
  destroyImage(gpu_, resources.image);
  if (resources.set) vkFreeDescriptorSets(gpu_.device(), resources.pool, 1, &resources.set);
}

// Meshes, textures and materials that no longer exist give up their GPU copies, once no frame in
// flight can still be drawing them. A material goes before its pictures, which it keeps alive.
void Renderer::retireUnused() {
  std::erase_if(materials_, [&](auto& entry) {
    if (!entry.second.material.expired()) return false;
    retire({recordings_, {}, {}, entry.second.pool, entry.second.set});
    return true;
  });
  // A mesh neither drawn nor asked for in a while gives up its copy too, so GPU memory follows what's
  // drawn; it's copied again when it's next wanted.
  std::erase_if(meshes_, [&](auto& entry) {
    if (!entry.second.mesh.expired() && seconds_ - entry.second.used <= kKeepSeconds) return false;
    retireMesh(entry.second);
    return true;
  });
  std::erase_if(textures_, [&](auto& entry) {
    if (!entry.second.texture.expired()) return false;
    retire({recordings_, {}, entry.second.image});
    return true;
  });
  // Meshes' copies are freed a few at a time, so a world's worth gone at once doesn't hold up a frame.
  constexpr std::uint32_t kMeshesFreed = 64;
  std::uint32_t meshesFreed = 0;
  std::erase_if(retired_, [&](Retired& old) {
    if (recordings_ - old.at <= kFramesInFlight) return false;
    if (old.mesh && meshesFreed++ >= kMeshesFreed) return false;
    release(old);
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
  uploads_ = {};
  retireUnused();
  // Counting this frame's work: each pass's shader runs are a query of their own.
  Work* work = counting_;
  bool queries = work && workQueries_;
  if (queries) vkCmdResetQueryPool(commands, workQueries_, 0, static_cast<std::uint32_t>(work->passes.size() + 1));
  cloudShadeCounted_ = false;
  auto beginPass = [&](std::size_t pass) {
    if (!work) return;
    work->passes[pass].happened = true;
    if (queries) vkCmdBeginQuery(commands, workQueries_, static_cast<std::uint32_t>(pass), 0);
  };
  auto endPass = [&](std::size_t pass) {
    if (queries) vkCmdEndQuery(commands, workQueries_, static_cast<std::uint32_t>(pass));
  };
  // Timing this frame's stages: a timestamp once everything before it has finished.
  bool timed = timing_ && stageQueries_;
  if (timed) vkCmdResetQueryPool(commands, stageQueries_, 0, static_cast<std::uint32_t>(kStages.size() + 1));
  auto stamp = [&](std::uint32_t at) {
    if (timed) vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, stageQueries_, at);
  };

  // This frame's instances, grouped by mesh and material: the boxes first, then the models drawn
  // with each mesh and material together. Any new textures are copied to the GPU on the way.
  struct Batch {
    const GpuMesh* mesh;
    VkDescriptorSet material;
    MaterialConstants constants;
    std::uint32_t first;
    std::uint32_t count;
  };
  std::vector<Batch> batches;
  std::vector<Instance> instanceList;
  instanceList.reserve(scene.boxes.size() + scene.models.size());
  VkDescriptorSet plainSet = gpuMaterial(commands, plain_).set;
  if (!scene.boxes.empty()) {
    batches.push_back({&gpuMesh(cube_), plainSet, constantsOf(*plain_), 0, static_cast<std::uint32_t>(scene.boxes.size())});
    for (const Box& box : scene.boxes) instanceList.push_back(instanceOf(box.transform, box.color, box.surface));
  }
  // This frame's poses, each written once however many models share it.
  std::vector<glm::mat4> poseList;
  std::unordered_map<const std::vector<glm::mat4>*, std::uint32_t> poseOffsets;
  auto poseOffset = [&](const std::shared_ptr<const std::vector<glm::mat4>>& pose) {
    if (!pose || pose->empty()) return kNoPose;
    auto [found, added] = poseOffsets.try_emplace(pose.get(), static_cast<std::uint32_t>(poseList.size()));
    if (added) poseList.insert(poseList.end(), pose->begin(), pose->end());
    return found->second;
  };
  std::vector<const Model*> models;
  models.reserve(scene.models.size());
  for (const Model& model : scene.models) {
    if (model.mesh && !model.mesh->indices.empty()) models.push_back(&model);
  }
  // Batches come in the order the scene first lists their mesh and material, so the same scene
  // is drawn in the same order every run (memory addresses differ from run to run), and what's
  // listed first is drawn first.
  auto sameBatch = [](const Model* model) { return std::tuple(model->material.get(), model->mesh.get()); };
  std::map<std::tuple<const Material*, const Mesh*>, std::size_t> firstListed;
  for (const Model* model : models) firstListed.try_emplace(sameBatch(model), firstListed.size());
  std::ranges::stable_sort(models, {}, [&](const Model* model) { return firstListed.at(sameBatch(model)); });
  for (std::size_t i = 0; i < models.size();) {
    std::size_t end = i;
    while (end < models.size() && sameBatch(models[end]) == sameBatch(models[i])) ++end;
    const std::shared_ptr<const Material>& material = models[i]->material ? models[i]->material : plain_;
    batches.push_back({&gpuMesh(models[i]->mesh), gpuMaterial(commands, material).set, constantsOf(*material),
                       static_cast<std::uint32_t>(instanceList.size()), static_cast<std::uint32_t>(end - i)});
    for (; i < end; ++i) {
      instanceList.push_back(instanceOf(models[i]->transform, models[i]->color, models[i]->surface, poseOffset(models[i]->pose)));
    }
  }
  // Then the meshes asked for, as many as the frame's copying allows after what it draws, and always
  // one, so they're never held back for long by new meshes drawn every frame.
  std::size_t copied = 0;
  for (const std::shared_ptr<const Mesh>& mesh : asked_) {
    if (ready(mesh)) continue;
    if (copied > 0 && uploads_.bytes >= kUploadBytes) break;
    gpuMesh(mesh);
    ++copied;
  }
  asked_.clear();
  askedSet_.clear();

  // Draws every batch with `pipeline`, or `cutoutPipeline` for those whose material is cut out.
  auto drawBatches = [&](VkPipeline pipeline, VkPipeline cutoutPipeline, VkDescriptorSet frameSet, const GpuBuffer& instances,
                         std::size_t pass) {
    VkPipeline bound = VK_NULL_HANDLE;
    beginPass(pass);
    for (const Batch& batch : batches) {
      if (work) {
        Work::Pass& counted = work->passes[pass];
        counted.draws += 1;
        counted.shapes += batch.count;
        counted.triangles += std::uint64_t{batch.mesh->indexCount / 3} * batch.count;
      }
      VkPipeline wanted = batch.constants.settings.x > 0.5f ? cutoutPipeline : pipeline;
      if (wanted != bound) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, wanted);
        if (bound == VK_NULL_HANDLE) {
          vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 0, 1, &frameSet, 0, nullptr);
        }
        bound = wanted;
      }
      vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, litLayout_, 1, 1, &batch.material, 0, nullptr);
      vkCmdPushConstants(commands, litLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(MaterialConstants),
                         &batch.constants);
      const GpuMesh& mesh = *batch.mesh;
      VkBuffer vertexBuffers[] = {mesh.buffer.buffer, instances.buffer, mesh.bends ? mesh.buffer.buffer : zeros_.buffer,
                                  mesh.colored ? mesh.buffer.buffer : white_.buffer};
      VkDeviceSize offsets[] = {0, 0, mesh.bends ? mesh.influences : 0, mesh.colored ? mesh.colors : 0};
      vkCmdBindVertexBuffers(commands, 0, 4, vertexBuffers, offsets);
      vkCmdBindIndexBuffer(commands, mesh.buffer.buffer, mesh.indices, VK_INDEX_TYPE_UINT32);
      vkCmdDrawIndexed(commands, batch.mesh->indexCount, batch.count, 0, 0, batch.first);
    }
    endPass(pass);
  };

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

  // The poses, in a buffer of this frame's own, grown when they outgrow it. Nothing in flight
  // uses this frame's descriptor set any more, so it can point at a new buffer.
  GpuBuffer& poses = poses_[frame % kFramesInFlight];
  VkDeviceSize posesNeeded = poseList.size() * sizeof(glm::mat4);
  if (poses.size < posesNeeded) {
    destroyBuffer(gpu_, poses);
    poses = createBuffer(gpu_, posesNeeded * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    VkDescriptorBufferInfo posesInfo{poses.buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = frameSets_[frame % kFramesInFlight];
    write.dstBinding = 3;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &posesInfo;
    vkUpdateDescriptorSets(gpu_.device(), 1, &write, 0, nullptr);
  }
  if (!poseList.empty()) {
    std::memcpy(poses.mapped, poseList.data(), posesNeeded);
    flush(gpu_, poses);
  }

  // This frame's camera and lights.
  float aspect = static_cast<float>(size_.width) / static_cast<float>(std::max(1u, size_.height));
  glm::mat4 view = glm::lookAt(scene.camera.position, scene.camera.target, scene.camera.up);
  // Depth reversed: 1 at the near plane, 0 at the far one. A float is finest near 0, which offsets
  // how a perspective's depth crowds toward the far plane, so depth is about as precise at every
  // distance. Ordered from 0 to 1, distant surfaces only a few hundred meters apart could not be
  // told apart tens of kilometers off, and flickered in front of each other as the camera moved.
  glm::mat4 projection = glm::perspective(scene.camera.verticalFov, aspect, scene.camera.farPlane, scene.camera.nearPlane);
  projection[1][1] *= -1.0f;  // Vulkan's y axis points down
  glm::mat4 viewProjection = projection * view;
  // Inverted in double precision: with the far plane thousands of times farther than the near
  // one, single precision can't hold the inverse.
  glm::mat4 inverseViewProjection = glm::mat4(glm::inverse(glm::dmat4(viewProjection)));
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
  bool atmosphere = scene.sky == Sky::Atmosphere;
  data.cloudShade = glm::vec4(0.0f, 0.0f, 0.0f, -1.0f);
  data.cloudShadeSun = glm::vec4(0.0f);
  if (atmosphere && scene.clouds && scene.clouds->shadows) {
    CloudRenderer::ShadePlacement placement = CloudRenderer::shadePlacement(*scene.clouds, scene.camera.position, scene.sunDirection);
    data.cloudShade = glm::vec4(placement.middle, placement.perMeter, scene.clouds->base);
    data.cloudShadeSun = glm::vec4(placement.sunward.x / placement.sunward.y, placement.sunward.z / placement.sunward.y, placement.distinct,
                                   std::max(scene.clouds->thickness, 1.0f));
  }
  data.skySettings = glm::vec4(atmosphere ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
  for (int c = 0; c < 3; ++c) data.starRotation[c] = glm::vec4(scene.starRotation[c], 0.0f);
  bool shadows = scene.shadows && !batches.empty();
  if (shadows) {
    ShadowArea area = shadowArea(scene, aspect);
    glm::mat4 shadowMatrix = shadowMatrixFor(area);
    for (int c = 0; c < 4; ++c) data.shadowMatrix[c] = shadowMatrix[c];
    float texelWorld = area.texel;
    data.shadowSettings = glm::vec4(1.0f, 1.0f / static_cast<float>(kShadowMapSize), texelWorld * 1.5f, 0.0f);
  }
  GpuBuffer& frameData = frameData_[frame % kFramesInFlight];
  std::memcpy(frameData.mapped, &data, sizeof(data));
  flush(gpu_, frameData);
  VkDescriptorSet frameSet = frameSets_[frame % kFramesInFlight];

  // With an atmosphere, the sky and the light on the ground first, which everything drawn reads;
  // the exposure settles at once on the first such frame, then adapts.
  bool settle = atmosphere && !settled_;
  settled_ = atmosphere;
  seconds_ += frameSeconds_;
  Finish::Constants finishing{glm::vec4(atmosphere ? 1.0f : 0.0f, static_cast<float>(std::fmod(seconds_, 3600.0)),
                                        static_cast<float>(recordings_ % 1024), scene.sunSize),
                              glm::vec4(0.0f, settle ? 1.0f : 0.0f, frameSeconds_, scene.exposureCompensation),
                              glm::vec4(0.0f)};
  {
    glm::vec4 clip = viewProjection * glm::vec4(glm::normalize(scene.sunDirection), 0.0f);
    bool ahead = atmosphere && clip.w > 0.0f;
    glm::vec2 at = ahead ? glm::vec2(clip.x, clip.y) / clip.w * 0.5f + 0.5f : glm::vec2(0.0f);
    finishing.sun = glm::vec4(at, glm::degrees(scene.camera.verticalFov), ahead ? 1.0f : 0.0f);
    // The horizon dips below level as the camera rises, by how far round the Earth it sees.
    constexpr double kEarthRadius = 6360000.0;
    double height = std::max(static_cast<double>(scene.camera.position.y), 2.0);
    double dip = std::acos(kEarthRadius / (kEarthRadius + height));
    double above = std::asin(std::clamp(static_cast<double>(glm::normalize(scene.sunDirection).y), -1.0, 1.0)) + dip;
    finishing.horizon = glm::vec4(static_cast<float>(glm::degrees(above)), 1.0f, 0.0f, 0.0f);
  }
  stamp(0);
  if (atmosphere) {
    Atmosphere::Settings air{glm::vec4(glm::normalize(scene.sunDirection), 0.0f), glm::vec4(scene.sunColor, 0.0f), finishing.exposure};
    air.settings.x = scene.camera.position.y;
    beginPass(0);
    atmosphere_->record(commands, air);
    endPass(0);
  }
  stamp(1);

  // The water's waves, worked out for this frame before anything is drawn.
  bool water = scene.water && water_->available();
  if (water) {
    beginPass(1);
    water_->prepare(commands, frame, *scene.water, scene.camera.position, [this](GpuBuffer buffer) { retire({recordings_, {buffer}}); });
    endPass(1);
  } else {
    water_->shore().rest(frame);
  }
  stamp(2);

  // Clouds are lit by the atmosphere's light, so only a scene with one has them. What draws them,
  // and the one-sample copy of a multisampled depth they read, are made with the first such frame.
  bool clouds = scene.clouds && atmosphere;
  if (clouds && !clouds_) clouds_ = std::make_unique<CloudRenderer>(gpu_, frameLayout_, hdrFormat_);
  if (clouds && samples_ != VK_SAMPLE_COUNT_1_BIT && !depthResolved_.image) {
    depthResolved_ = createImage(gpu_, depthFormat_, size_, VK_SAMPLE_COUNT_1_BIT,
                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
  }
  bool resolveDepth = clouds && samples_ != VK_SAMPLE_COUNT_1_BIT;
  if (clouds) finishing.horizon.y = std::clamp(scene.clouds->metered, 0.0f, 1.0f);
  // The clouds' shadow picture for the scene's shaders, or, with no cloud shadows, a picture that's
  // always there, which they don't read. Nothing in flight uses this frame's set any more.
  {
    VkDescriptorImageInfo shadeInfo = clouds && scene.clouds->shadows
                                          ? clouds_->shadePicture()
                                          : VkDescriptorImageInfo{atmosphere_->sampler(), atmosphere_->skyView(), VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet shadeWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSet, 13, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    &shadeInfo, nullptr, nullptr};
    vkUpdateDescriptorSets(gpu_.device(), 1, &shadeWrite, 0, nullptr);
  }
  CloudRenderer::Frame cloudFrame{frame,
                                  frameSet,
                                  resolveDepth ? depthResolved_.view : depth_.view,
                                  size_,
                                  scene.camera.verticalFov,
                                  scene.camera.position,
                                  scene.sunDirection,
                                  [this](GpuImage image) { retire({recordings_, {}, image}); },
                                  {},
                                  {}};

  // The shadow pass: every shape's depth as the sun sees it, before the scene reads it.
  if (shadows) {
    constexpr VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    imageBarrier(commands, shadowMap_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE, depthStages,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo shadowDepth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    shadowDepth.imageView = shadowMap_.view;
    shadowDepth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    shadowDepth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    shadowDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    shadowDepth.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo shadowRendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    shadowRendering.renderArea = {{0, 0}, {kShadowMapSize, kShadowMapSize}};
    shadowRendering.layerCount = 1;
    shadowRendering.pDepthAttachment = &shadowDepth;
    vkCmdBeginRendering(commands, &shadowRendering);
    VkViewport shadowViewport{0.0f, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize), 0.0f, 1.0f};
    VkRect2D shadowScissor{{0, 0}, {kShadowMapSize, kShadowMapSize}};
    vkCmdSetViewport(commands, 0, 1, &shadowViewport);
    vkCmdSetScissor(commands, 0, 1, &shadowScissor);
    drawBatches(shadowPipeline_, shadowCutoutPipeline_, frameSet, instances, 2);
    vkCmdEndRendering(commands);
    imageBarrier(commands, shadowMap_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  }
  // The clouds' shadow picture, before the scene reads it: its work is counted with the shadows'.
  if (clouds) {
    cloudFrame.begun = [&] {
      if (queries) vkCmdBeginQuery(commands, workQueries_, static_cast<std::uint32_t>(work->passes.size()), 0);
      cloudShadeCounted_ = queries;
    };
    cloudFrame.ending = [&] {
      if (queries) vkCmdEndQuery(commands, workQueries_, static_cast<std::uint32_t>(work->passes.size()));
    };
    clouds_->shade(commands, *scene.clouds, cloudFrame);
    cloudFrame.begun = [&] { beginPass(6); };
    cloudFrame.ending = [&] { endPass(6); };
  }
  stamp(3);


  // Attachments start fresh each frame. The barriers also wait for the previous frame's reading of
  // the drawn picture and copy out of the finished one before drawing over them.
  imageBarrier(commands, hdr_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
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
  // The depth may have been read by the last frame's clouds since it was drawn.
  constexpr VkPipelineStageFlags2 depthUsers = depthStages | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  imageBarrier(commands, depth_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
               depthUsers, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, depthStages,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
  if (resolveDepth) {
    imageBarrier(commands, depthResolved_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                 depthUsers, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, depthUsers, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
  }

  // The sky color is linear, as the picture is, so clearing with it shows the same color as haze.
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  glm::vec3 clear = atmosphere ? glm::vec3(0.0f) : scene.skyColor;
  color.clearValue.color = {{clear.r, clear.g, clear.b, 1.0f}};
  if (multisampled_.image) {
    color.imageView = multisampled_.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    color.resolveImageView = hdr_.view;
    color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  } else {
    color.imageView = hdr_.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  }
  VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  depth.imageView = depth_.view;
  depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
  depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  // Kept only for clouds, which stop at what the scene drew: the depth itself, or one sample of it.
  depth.storeOp = clouds && !resolveDepth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
  depth.clearValue.depthStencil = {0.0f, 0};  // the far plane: depth is reversed
  if (resolveDepth) {
    depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    depth.resolveImageView = depthResolved_.view;
    depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
  }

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

  drawBatches(litPipeline_, litCutoutPipeline_, frameSet, instances, 3);
  stamp(4);

  // The sky last, so it's shaded only where nothing else was drawn.
  SkyPushConstants sky{glm::vec4(scene.stars ? 1.0f : 0.0f, scene.camera.verticalFov / static_cast<float>(std::max(1u, size_.height)),
                                 scene.sunSize, 0.0f)};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, skyLayout_, 0, 1, &frameSet, 0, nullptr);
  vkCmdPushConstants(commands, skyLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(sky), &sky);
  beginPass(4);
  vkCmdDraw(commands, 3, 1, 0, 0);
  endPass(4);
  stamp(5);
  if (work) {
    work->passes[4].draws = 1;
    work->passes[4].shapes = 1;
    work->passes[4].triangles = 1;
  }

  // The water last of all, over what's under it.
  if (water) {
    beginPass(5);
    std::uint64_t triangles = water_->draw(commands, frame, frameSet);
    endPass(5);
    if (work) {
      work->passes[5].draws = 1;
      work->passes[5].shapes = 1;
      work->passes[5].triangles = triangles;
    }
  }

  stamp(6);
  if (!clouds) {
    stamp(7);
    stamp(8);
  }
  vkCmdEndRendering(commands);

  // The clouds, over everything the scene drew: their sight lines followed into their own picture,
  // each stopping at the scene's depth, then that picture laid over the scene's.
  if (clouds) {
    const GpuImage& sceneDepth = resolveDepth ? depthResolved_ : depth_;
    imageBarrier(commands, sceneDepth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthStages | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    clouds_->march(commands, cloudFrame);
    stamp(7);
    VkRenderingAttachmentInfo under{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    under.imageView = hdr_.view;
    under.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    under.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    under.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo blending{VK_STRUCTURE_TYPE_RENDERING_INFO};
    blending.renderArea = {{0, 0}, size_};
    blending.layerCount = 1;
    blending.colorAttachmentCount = 1;
    blending.pColorAttachments = &under;
    vkCmdBeginRendering(commands, &blending);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    beginPass(7);
    clouds_->blend(commands, cloudFrame);
    endPass(7);
    vkCmdEndRendering(commands);
    stamp(8);
    if (work) {
      for (std::size_t pass : {std::size_t{6}, std::size_t{7}}) {
        work->passes[pass].draws = 1;
        work->passes[pass].shapes = 1;
        work->passes[pass].triangles = 1;
      }
    }
  }

  // Finishing: with an atmosphere, the exposure adapts to what was drawn; then the picture is
  // finished into the image, and the overlay drawn over it.
  imageBarrier(commands, hdr_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  if (atmosphere) {
    beginPass(8);
    finish_->recordExposure(commands, finishing);
    endPass(8);
  }
  stamp(9);
  VkRenderingAttachmentInfo picture{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  picture.imageView = resolved_.view;
  picture.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  picture.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  picture.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo finishRendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
  finishRendering.renderArea = {{0, 0}, size_};
  finishRendering.layerCount = 1;
  finishRendering.colorAttachmentCount = 1;
  finishRendering.pColorAttachments = &picture;
  vkCmdBeginRendering(commands, &finishRendering);
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &scissor);
  beginPass(9);
  finish_->recordFinish(commands, finishing);
  endPass(9);
  stamp(10);
  if (work) {
    work->passes[9].draws = 1;
    work->passes[9].shapes = 1;
    work->passes[9].triangles = 1;
  }
  if (overlay) {
    beginPass(10);
    overlay(commands);
    endPass(10);
  }
  stamp(11);
  vkCmdEndRendering(commands);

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

void Renderer::drawAndWait(const Scene& scene, const Overlay& overlay, Work* work, StageTimes* times) {
  if (work) *work = {};
  if (times) *times = {};
  if (mode_ == Mode::Scene) {
    counting_ = work;
    timing_ = times;
  }
  gpu_.submitAndWait([&](VkCommandBuffer commands) { record(commands, 0, scene, overlay); });
  if (timing_ && stageQueries_) {
    std::array<std::uint64_t, kStages.size() + 1> ticks{};
    check(vkGetQueryPoolResults(gpu_.device(), stageQueries_, 0, static_cast<std::uint32_t>(ticks.size()), sizeof(ticks), ticks.data(),
                                sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
          "Reading the stage timers");
    for (std::size_t i = 0; i < kStages.size(); ++i) {
      std::uint64_t elapsed = ((ticks[i + 1] & timestampMask_) - (ticks[i] & timestampMask_)) & timestampMask_;
      timing_->milliseconds[i] = static_cast<double>(elapsed) * nanosecondsPerTick_ / 1e6;
    }
    timing_->measured = true;
  }
  timing_ = nullptr;
  if (!counting_) return;
  counting_ = nullptr;
  work->shaderRunsCounted = workQueries_ != VK_NULL_HANDLE;
  for (std::size_t i = 0; i < work->passes.size() && workQueries_; ++i) {
    Work::Pass& pass = work->passes[i];
    if (!pass.happened) continue;
    std::uint64_t runs[3];
    check(vkGetQueryPoolResults(gpu_.device(), workQueries_, static_cast<std::uint32_t>(i), 1, sizeof(runs), runs, sizeof(runs),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
          "Reading the frame's work");
    pass.vertexRuns = runs[0];
    pass.pixelRuns = runs[1];
    pass.computeRuns = runs[2];
  }
  if (cloudShadeCounted_) {
    std::uint64_t runs[3];
    check(vkGetQueryPoolResults(gpu_.device(), workQueries_, static_cast<std::uint32_t>(work->passes.size()), 1, sizeof(runs), runs, sizeof(runs),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
          "Reading the frame's work");
    Work::Pass& shadowing = work->passes[2];
    shadowing.happened = true;
    shadowing.draws += 1;
    shadowing.shapes += 1;
    shadowing.triangles += 1;
    shadowing.vertexRuns += runs[0];
    shadowing.pixelRuns += runs[1];
  }
  // The scene's color, eight bytes a sample, and its depth, four; resolved to color alone.
  std::uint64_t pixels = std::uint64_t{size_.width} * size_.height;
  work->samples = static_cast<std::uint32_t>(samples_);
  work->drawnBytes = pixels * work->samples * (8 + 4);
  work->resolvedBytes = samples_ == VK_SAMPLE_COUNT_1_BIT ? 0 : pixels * 8;
  // With clouds: their own picture, drawn over each frame, and the copy of a multisampled depth.
  if (work->passes[6].happened) {
    work->drawnBytes += clouds_->pictureBytes();
    if (depthResolved_.image) work->resolvedBytes += pixels * 4;
  }
  for (const auto& [key, texture] : textures_) work->textureBytes += texture.bytes;
  for (const auto& [key, mesh] : meshes_) work->meshBytes += mesh.buffer.size;
  work->meshBytes += zeros_.size + white_.size;
  work->meshes = static_cast<std::uint32_t>(meshes_.size());
  VmaTotalStatistics statistics;
  vmaCalculateStatistics(gpu_.allocator(), &statistics);
  work->gpuBytes = statistics.total.statistics.allocationBytes;
}

}  // namespace archipelago::render
