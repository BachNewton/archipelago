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

constexpr float kGravity = 9.81f;
// The surface moves up to this far from the camera, fading out over the second half; beyond, the
// waves only shade it.
constexpr float kMovingReach = 3000.0f;

// The waves: three patches of unrelated sizes, so their repeats never line up, each 256 points
// across, with 9 sizes of each picture, from the full one down to a single averaged point.
constexpr std::uint32_t kWavePoints = 256;
constexpr std::uint32_t kPatches = 3;
constexpr std::uint32_t kWaveLevels = 9;
// The largest patch is this many of the sea's main waves across, within these bounds, so the main
// waves are always in it, however short the fetch makes them: in a smaller patch their repeat would
// show from afar. The others are fixed shares of it.
constexpr float kMainWavesAcross = 15.0f;
constexpr float kSmallestLargest = 100.0f, kBiggestLargest = 400.0f;
constexpr std::array<float, kPatches> kPatchShares{1.0f, 1.0f / 5.68f, 1.0f / 34.8f};
// How far points move sideways toward the crests, as a share of the waves' own motion: the crests
// sharpen and the troughs widen, as on real wind waves.
constexpr float kSideways = 0.85f;
// Foam grown afresh is grown over this many tenths of a second of the waves moving, long enough
// for it to come to as much as it holds in motion.
constexpr int kFoamWarmUp = 80;
// The bubble pattern foam is drawn with (kBubblePoints in water_data.slang), and its sizes.
constexpr std::uint32_t kBubblePoints = 512;
constexpr std::uint32_t kBubbleLevels = 10;
// The waves repeat in time after this many seconds (kWaveRepeat in water_data.slang).
constexpr double kWaveRepeat = 1000.0;

// Matches WaterData in water_data.slang.
struct WaterData {
  glm::vec4 surface;
  glm::vec4 absorption;
  glm::vec4 scattering;
  glm::vec4 ground;
  glm::vec4 placement;
  glm::vec4 wind;
  glm::vec4 sizes;
  glm::vec4 bands;
  glm::vec4 peak;
  glm::vec4 gusts;
  glm::vec4 foam;
  glm::vec4 foamLook;
  glm::vec4 foamGlow;
  glm::vec4 debug;
};

// Matches WaveStep in waves.slang.
struct WaveStep {
  float time;
  std::uint32_t into;
  float seconds;
};

std::uint32_t groups(std::uint32_t size) { return (size + 7) / 8; }

// The waves' spectrum for a wind and fetch, after JONSWAP: wind blowing over a short fetch raises a
// sea whose waves peak at a higher frequency, shorter and lower, than over a long one; the peak
// never falls below a fully developed sea's. Returns its peak (radians a second), its strength
// (alpha) and the peak's wavenumber.
glm::vec3 spectrumPeak(float speed, float fetch) {
  float wind = std::max(speed, 0.05f);
  float reach = std::max(fetch, 100.0f);
  float peak = 22.0f * std::cbrt(kGravity * kGravity / (wind * reach));
  peak = std::max(peak, 0.855f * kGravity / wind);
  float alpha = std::max(0.076f * std::pow(wind * wind / (reach * kGravity), 0.22f), 0.0081f);
  return {peak, alpha, peak * peak / kGravity};
}

// JONSWAP's density of the sea's height variance at a frequency (as in waves.slang).
float jonswap(float omega, glm::vec3 peak) {
  float sigma = omega <= peak.x ? 0.07f : 0.09f;
  float r = std::exp(-(omega - peak.x) * (omega - peak.x) / (2.0f * sigma * sigma * peak.x * peak.x));
  return peak.y * kGravity * kGravity / std::pow(omega, 5.0f) * std::exp(-1.25f * std::pow(peak.x / omega, 4.0f)) * std::pow(3.3f, r);
}

// Where a normal distribution has this share of its values below, in standard deviations from its
// middle (Acklam's approximation, good to about one part in a billion).
float belowShare(double share) {
  share = std::clamp(share, 1e-9, 1.0 - 1e-9);
  constexpr double a[] = {-3.969683028665376e+01, 2.209460984245205e+02, -2.759285104469687e+02, 1.383577518672690e+02,
                          -3.066479806614716e+01, 2.506628277459239e+00};
  constexpr double b[] = {-5.447609879822406e+01, 1.615858368580409e+02, -1.556989798598866e+02, 6.680131188771972e+01,
                          -1.328068155288572e+01};
  constexpr double c[] = {-7.784894002430293e-03, -3.223964580411365e-01, -2.400758277161838e+00, -2.549671010676063e+00,
                          4.374664141464968e+00, 2.938163982698783e+00};
  constexpr double d[] = {7.784695709041462e-03, 3.224671290700398e-01, 2.445134137142996e+00, 3.754408661907416e+00};
  auto tail = [&](double q) {
    return (((((c[0] * q + c[1]) * q + c[2]) * q + c[3]) * q + c[4]) * q + c[5]) / ((((d[0] * q + d[1]) * q + d[2]) * q + d[3]) * q + 1.0);
  };
  if (share < 0.02425) return static_cast<float>(tail(std::sqrt(-2.0 * std::log(share))));
  if (share > 1.0 - 0.02425) return static_cast<float>(-tail(std::sqrt(-2.0 * std::log(1.0 - share))));
  double q = share - 0.5, r = q * q;
  return static_cast<float>((((((a[0] * r + a[1]) * r + a[2]) * r + a[3]) * r + a[4]) * r + a[5]) * q /
                            (((((b[0] * r + b[1]) * r + b[2]) * r + b[3]) * r + b[4]) * r + 1.0));
}

// The squeeze below which the main patch's crests break, so that foam covers about the share of the
// sea real whitecaps do at this wind, times `amount`: Monahan and O'Muircheartaigh's 3.84e-6 U^3.41
// (1% at 10 m/s), leveling off toward 12% in the strongest winds, as later measurements found. The
// squeeze across the patch is spread as a bell curve about 1, as wide as the sideways push times its
// waves' root mean square slope. Foam lasting covers more than is breaking at any moment, the more
// the shorter the waves' period, as a short crest breaks again on its next pass before its foam has
// faded, and a little less where breaking is rare and its patches small (measured by simulating the
// foam over winds from 8 to 32 m/s and fetches from half a km to 200).
float breaksBelow(float speed, glm::vec3 peak, float lowest, float highest, float amount, float fade) {
  if (speed < 0.5f || amount <= 0.0f) return -1.0f;
  constexpr int kSteps = 256;
  float from = std::log(std::sqrt(kGravity * lowest)), to = std::log(std::sqrt(kGravity * highest)), step = (to - from) / kSteps;
  float slopes = 0.0f;
  for (int i = 0; i < kSteps; ++i) {
    float omega = std::exp(from + (static_cast<float>(i) + 0.5f) * step);
    float k = omega * omega / kGravity;
    slopes += k * k * jonswap(omega, peak) * omega * step;
  }
  float spread = kSideways * std::sqrt(slopes);
  float measured = 3.84e-6f * std::pow(speed, 3.41f);
  float covered = std::min(measured / (1.0f + measured / 0.12f) * amount, 0.5f);
  float lasting = 7.8f * std::pow(2.0f * std::numbers::pi_v<float> / peak.x, -0.4f) * fade / 4.0f;
  float breaking = covered / lasting;
  constexpr float kRare = 0.004f;
  if (breaking < kRare) breaking = std::pow(covered * std::pow(kRare, 0.3f) / lasting, 1.0f / 1.3f);
  return 1.0f + spread * belowShare(breaking);
}

// An image holding a picture per layer, with `levels` sizes of each.
GpuImage createLayered(Gpu& gpu, VkFormat format, std::uint32_t layers, std::uint32_t levels, VkImageUsageFlags usage,
                       std::uint32_t points = kWavePoints) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {points, points, 1};
  info.mipLevels = levels;
  info.arrayLayers = layers;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  GpuImage image;
  check(vmaCreateImage(gpu.allocator(), &info, &allocation, &image.image, &image.allocation, nullptr), "Creating the waves' pictures");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = image.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  viewInfo.format = format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, layers};
  check(vkCreateImageView(gpu.device(), &viewInfo, nullptr, &image.view), "Creating the waves' picture view");
  return image;
}

// A square picture with `levels` sizes of it, read as one picture.
GpuImage createMipmapped(Gpu& gpu, VkFormat format, std::uint32_t size, std::uint32_t levels) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {size, size, 1};
  info.mipLevels = levels;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  GpuImage image;
  check(vmaCreateImage(gpu.allocator(), &info, &allocation, &image.image, &image.allocation, nullptr), "Creating the ground's heights");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = image.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format = format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
  check(vkCreateImageView(gpu.device(), &viewInfo, nullptr, &image.view), "Creating the ground's heights view");
  return image;
}

// A view of an image's full-size pictures alone, for a compute shader to write.
VkImageView fullSizeView(Gpu& gpu, const GpuImage& image, VkFormat format, std::uint32_t layers) {
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = image.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  viewInfo.format = format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
  VkImageView view;
  check(vkCreateImageView(gpu.device(), &viewInfo, nullptr, &view), "Creating the waves' picture view");
  return view;
}

}  // namespace

// The waves' own height: four times the square root of the spectrum's whole variance, summed over
// its frequencies as waves.slang draws them (the directions' spread adds up to one).
float Water::waveHeight() const {
  float speed = glm::length(wind);
  if (speed < 0.05f) return 0.0f;
  glm::vec3 peak = spectrumPeak(speed, fetch);
  constexpr int kSteps = 512;
  float from = std::log(0.3f * peak.x), to = std::log(30.0f * peak.x), step = (to - from) / kSteps;
  float variance = 0.0f;
  for (int i = 0; i < kSteps; ++i) {
    float omega = std::exp(from + (static_cast<float>(i) + 0.5f) * step);
    variance += jonswap(omega, peak) * omega * step;
  }
  return 4.0f * std::sqrt(variance);
}

WaterRenderer::WaterRenderer(Gpu& gpu, VkDescriptorSetLayout frameLayout, Target target)
    : gpu_(gpu), target_(target), frameLayout_(frameLayout) {
  VkDevice device = gpu_.device();
  // The water's data, the ground's heights, the waves' three pictures, the two foam pictures and
  // the bubble pattern.
  constexpr VkShaderStageFlags both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutBinding bindings[] = {
      {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, both, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
      {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
      {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
      {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
      {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
      {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr},
  };
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 8;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "Creating the water's layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7 * kFramesInFlight}};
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
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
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
    imageBarrier(commands, none_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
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
  createWaves();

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
  if (gpu_.dualSourceBlending()) {
    shader_ = shaderCode("water");
    pipeline_ = createPipeline("vertexMain", "fragmentMain");
  }
}

WaterRenderer::~WaterRenderer() {
  VkDevice device = gpu_.device();
  for (VkPipeline pipeline : {pipeline_, debugPipeline_}) {
    if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
  }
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
  destroyWavePipelines();
  if (wavesPipelineLayout_) vkDestroyPipelineLayout(device, wavesPipelineLayout_, nullptr);
  if (wavesPool_) vkDestroyDescriptorPool(device, wavesPool_, nullptr);
  if (wavesLayout_) vkDestroyDescriptorSetLayout(device, wavesLayout_, nullptr);
  if (waveSampler_) vkDestroySampler(device, waveSampler_, nullptr);
  for (VkImageView view : storeViews_) {
    if (view) vkDestroyImageView(device, view, nullptr);
  }
  for (GpuImage* image : {&spectrum_, &fieldsA_, &fieldsB_, &displacement_, &slopes_, &moments_, &foam_[0], &foam_[1], &bubbles_}) destroyImage(gpu_, *image);
}

void WaterRenderer::createWaves() {
  VkDevice device = gpu_.device();
  constexpr VkImageUsageFlags working = VK_IMAGE_USAGE_STORAGE_BIT;
  constexpr VkImageUsageFlags drawn =
      VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  spectrum_ = createLayered(gpu_, VK_FORMAT_R32G32B32A32_SFLOAT, kPatches, 1, working);
  fieldsA_ = createLayered(gpu_, VK_FORMAT_R32G32B32A32_SFLOAT, kPatches * 2, 1, working);
  fieldsB_ = createLayered(gpu_, VK_FORMAT_R32G32B32A32_SFLOAT, kPatches * 2, 1, working);
  displacement_ = createLayered(gpu_, VK_FORMAT_R16G16B16A16_SFLOAT, kPatches, kWaveLevels, drawn);
  slopes_ = createLayered(gpu_, VK_FORMAT_R16G16B16A16_SFLOAT, kPatches, kWaveLevels, drawn);
  moments_ = createLayered(gpu_, VK_FORMAT_R16G16B16A16_SFLOAT, kPatches, kWaveLevels, drawn);
  for (GpuImage& foam : foam_) foam = createLayered(gpu_, VK_FORMAT_R16_SFLOAT, 1, kWaveLevels, drawn);
  bubbles_ = createLayered(gpu_, VK_FORMAT_R16_SFLOAT, 1, kBubbleLevels, drawn, kBubblePoints);
  const GpuImage* drawnImages[] = {&displacement_, &slopes_, &moments_, &foam_[0], &foam_[1], &bubbles_};
  for (std::size_t i = 0; i < 6; ++i) {
    storeViews_[i] = fullSizeView(gpu_, *drawnImages[i], i < 3 ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R16_SFLOAT, i < 3 ? kPatches : 1);
  }

  // The patches repeat, and are read averaged over what each pixel covers, stretched along the
  // way it's seen at a slant.
  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.maxLod = static_cast<float>(kBubbleLevels);
  samplerInfo.anisotropyEnable = gpu_.anisotropy() > 1.0f ? VK_TRUE : VK_FALSE;
  samplerInfo.maxAnisotropy = gpu_.anisotropy();
  check(vkCreateSampler(device, &samplerInfo, nullptr, &waveSampler_), "Creating the waves' sampler");

  // The water's data, then the spectrum, the two working pictures, the three drawn-from pictures,
  // the two foam pictures and the bubble pattern, to write.
  constexpr std::uint32_t kStorage = 9;
  VkDescriptorSetLayoutBinding bindings[1 + kStorage];
  bindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  for (std::uint32_t i = 1; i <= kStorage; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 1 + kStorage;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &wavesLayout_), "Creating the waves' layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kStorage * kFramesInFlight}};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = kFramesInFlight;
  poolInfo.poolSizeCount = 2;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &wavesPool_), "Creating the waves' pool");
  std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
  layouts.fill(wavesLayout_);
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = wavesPool_;
  allocateInfo.descriptorSetCount = kFramesInFlight;
  allocateInfo.pSetLayouts = layouts.data();
  check(vkAllocateDescriptorSets(device, &allocateInfo, wavesSets_.data()), "Allocating the waves' sets");

  VkImageView storage[kStorage] = {spectrum_.view, fieldsA_.view,  fieldsB_.view,  storeViews_[0],
                                   storeViews_[1], storeViews_[2], storeViews_[3], storeViews_[4], storeViews_[5]};
  // The surface reads the three drawn-from pictures, both foam pictures, its data saying which
  // holds the newest foam, and the bubble pattern.
  constexpr std::uint32_t kSampled = 6;
  VkImageView sampled[kSampled] = {displacement_.view, slopes_.view, moments_.view, foam_[0].view, foam_[1].view, bubbles_.view};
  for (std::uint32_t frame = 0; frame < kFramesInFlight; ++frame) {
    VkDescriptorBufferInfo bufferInfo{data_[frame].buffer, 0, sizeof(WaterData)};
    VkDescriptorImageInfo storageInfo[kStorage], sampledInfo[kSampled];
    VkWriteDescriptorSet writes[1 + kStorage + kSampled]{};
    writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, wavesSets_[frame], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr,
                 &bufferInfo, nullptr};
    for (std::uint32_t i = 0; i < kStorage; ++i) {
      storageInfo[i] = {VK_NULL_HANDLE, storage[i], VK_IMAGE_LAYOUT_GENERAL};
      writes[1 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, wavesSets_[frame], 1 + i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                       &storageInfo[i], nullptr, nullptr};
    }
    for (std::uint32_t i = 0; i < kSampled; ++i) {
      sampledInfo[i] = {waveSampler_, sampled[i], VK_IMAGE_LAYOUT_GENERAL};
      writes[1 + kStorage + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[frame], 2 + i, 0, 1,
                                  VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &sampledInfo[i], nullptr, nullptr};
    }
    vkUpdateDescriptorSets(device, 1 + kStorage + kSampled, writes, 0, nullptr);
  }

  VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(WaveStep)};
  VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipelineLayoutInfo.setLayoutCount = 1;
  pipelineLayoutInfo.pSetLayouts = &wavesLayout_;
  pipelineLayoutInfo.pushConstantRangeCount = 1;
  pipelineLayoutInfo.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &wavesPipelineLayout_), "Creating the waves' pipeline layout");
  createWavePipelines(shaderCode("waves"));
}

void WaterRenderer::createWavePipelines(std::span<const std::uint32_t> spirv) {
  spectrumPipeline_ = createComputePipeline(gpu_, spirv, "spectrumMain", wavesPipelineLayout_);
  evolvePipeline_ = createComputePipeline(gpu_, spirv, "evolveMain", wavesPipelineLayout_);
  rowsPipeline_ = createComputePipeline(gpu_, spirv, "fourierRowsMain", wavesPipelineLayout_);
  columnsPipeline_ = createComputePipeline(gpu_, spirv, "fourierColumnsMain", wavesPipelineLayout_);
  assemblePipeline_ = createComputePipeline(gpu_, spirv, "assembleMain", wavesPipelineLayout_);
  foamPipeline_ = createComputePipeline(gpu_, spirv, "foamMain", wavesPipelineLayout_);
  bubblesPipeline_ = createComputePipeline(gpu_, spirv, "bubblesMain", wavesPipelineLayout_);
}

void WaterRenderer::destroyWavePipelines() {
  for (VkPipeline* pipeline : {&spectrumPipeline_, &evolvePipeline_, &rowsPipeline_, &columnsPipeline_, &assemblePipeline_, &foamPipeline_, &bubblesPipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
}

void WaterRenderer::reloadWaves(std::span<const std::uint32_t> spirv) {
  vkDeviceWaitIdle(gpu_.device());
  destroyWavePipelines();
  createWavePipelines(spirv);
  spectrumFor_ = glm::vec4(-1.0f);
}

// This frame's waves: the spectrum again if the wind or fetch changed, moved on in time,
// transformed into each patch's surface, written out, and averaged down into each picture's
// smaller copies, one size from the next.
void WaterRenderer::recordWaves(VkCommandBuffer commands, std::uint32_t frame, bool newSpectrum, float time, float seconds) {
  constexpr VkPipelineStageFlags2 compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_BLIT_BIT;
  constexpr VkAccessFlags2 storage = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  if (!wavesStarted_) {
    for (const GpuImage* image : {&spectrum_, &fieldsA_, &fieldsB_, &displacement_, &slopes_, &moments_, &foam_[0], &foam_[1], &bubbles_}) {
      imageBarrier(commands, image->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                   VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, compute | transfer, storage | VK_ACCESS_2_TRANSFER_WRITE_BIT);
    }
    // Both foam pictures start clear.
    VkClearColorValue clear{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (const GpuImage& foam : foam_) vkCmdClearColorImage(commands, foam.image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &range);
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, compute, storage);
    // The bubble pattern, once, with its smaller averaged copies.
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, wavesPipelineLayout_, 0, 1, &wavesSets_[frame], 0, nullptr);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, bubblesPipeline_);
    vkCmdDispatch(commands, groups(kBubblePoints), groups(kBubblePoints), 1);
    memoryBarrier(commands, compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    for (std::uint32_t level = 1; level < kBubbleLevels; ++level) {
      auto from = static_cast<std::int32_t>(kBubblePoints >> (level - 1)), to = static_cast<std::int32_t>(kBubblePoints >> level);
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
      blit.srcOffsets[1] = {from, from, 1};
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
      blit.dstOffsets[1] = {to, to, 1};
      vkCmdBlitImage(commands, bubbles_.image, VK_IMAGE_LAYOUT_GENERAL, bubbles_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
      memoryBarrier(commands, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    wavesStarted_ = true;
    newSpectrum = true;
  }
  // The last frame may still be drawing from the pictures this one rewrites.
  memoryBarrier(commands, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                compute | transfer, storage | VK_ACCESS_2_TRANSFER_WRITE_BIT);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, wavesPipelineLayout_, 0, 1, &wavesSets_[frame], 0, nullptr);
  auto step = [&](VkPipeline pipeline, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdDispatch(commands, x, y, z);
    memoryBarrier(commands, compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, compute | transfer, storage | VK_ACCESS_2_TRANSFER_READ_BIT);
  };
  if (newSpectrum) step(spectrumPipeline_, groups(kWavePoints), groups(kWavePoints), kPatches);
  // The waves at a time, and the foam moved on to it by `by` seconds.
  auto advance = [&](float at, float by) {
    WaveStep waveStep{at, 1 - newestFoam_, by};
    vkCmdPushConstants(commands, wavesPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(waveStep), &waveStep);
    step(evolvePipeline_, groups(kWavePoints), groups(kWavePoints), kPatches);
    step(rowsPipeline_, 1, kWavePoints, kPatches * 2);
    step(columnsPipeline_, 1, kWavePoints, kPatches * 2);
    step(assemblePipeline_, groups(kWavePoints), groups(kWavePoints), kPatches);
    step(foamPipeline_, groups(kWavePoints), groups(kWavePoints), 1);
    newestFoam_ = waveStep.into;
  };
  // With no foam yet, or after the water's time jumped, the foam is grown over the last few
  // seconds of the waves moving, so even a single frame shows it as it would be in motion.
  if (seconds < 0.0f) {
    for (int i = kFoamWarmUp; i > 0; --i) advance(time - static_cast<float>(i) * 0.1f, 0.1f);
    seconds = 0.0f;
  }
  advance(time, seconds);

  for (std::uint32_t level = 1; level < kWaveLevels; ++level) {
    auto from = static_cast<std::int32_t>(kWavePoints >> (level - 1)), to = static_cast<std::int32_t>(kWavePoints >> level);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, kPatches};
    blit.srcOffsets[1] = {from, from, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, kPatches};
    blit.dstOffsets[1] = {to, to, 1};
    for (const GpuImage* image : {&displacement_, &slopes_, &moments_}) {
      vkCmdBlitImage(commands, image->image, VK_IMAGE_LAYOUT_GENERAL, image->image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
    }
    blit.srcSubresource.layerCount = blit.dstSubresource.layerCount = 1;
    vkCmdBlitImage(commands, foam_[newestFoam_].image, VK_IMAGE_LAYOUT_GENERAL, foam_[newestFoam_].image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                   VK_FILTER_LINEAR);
    memoryBarrier(commands, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
  }
  memoryBarrier(commands, compute | transfer, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void WaterRenderer::setHeightMap(std::uint32_t frame, VkImageView view) {
  if (bound_[frame] == view) return;
  VkDescriptorImageInfo info{sampler_, view, VK_IMAGE_LAYOUT_GENERAL};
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
  for (VkPipeline* pipeline : {&pipeline_, &debugPipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
  shader_.assign(spirv.begin(), spirv.end());
  pipeline_ = createPipeline("vertexMain", "fragmentMain");
}

void WaterRenderer::prepare(VkCommandBuffer commands, std::uint32_t frame, const Water& water, glm::vec3 camera,
                            const std::function<void(GpuBuffer)>& retire) {
  frame %= kFramesInFlight;
  // A new height map is copied to the GPU, as half-precision heights.
  const HeightMap* map = water.ground.get();
  if (map && (map != heightMapAddress_ || heightMap_.lock() != water.ground) && map->resolution > 0 &&
      map->heights.size() >= std::size_t{map->resolution} * map->resolution) {
    if (heights_.image) oldHeights_.push_back(heights_);
    // The heights, with smaller averaged copies, so the far, widely spaced rings read the depth
    // averaged over the gaps between them.
    std::uint32_t n = map->resolution;
    auto levels = static_cast<std::uint32_t>(std::floor(std::log2(static_cast<float>(n)))) + 1;
    heights_ = createMipmapped(gpu_, VK_FORMAT_R16_SFLOAT, n, levels);
    GpuBuffer staging = createBuffer(gpu_, VkDeviceSize{n} * n * 2, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    auto* halves = static_cast<std::uint16_t*>(staging.mapped);
    for (std::size_t i = 0; i < std::size_t{n} * n; ++i) halves[i] = glm::packHalf1x16(map->heights[i]);
    vmaFlushAllocation(gpu_.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
    constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    imageBarrier(commands, heights_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {n, n, 1};
    vkCmdCopyBufferToImage(commands, staging.buffer, heights_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    for (std::uint32_t level = 1; level < levels; ++level) {
      memoryBarrier(commands, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
      auto from = static_cast<std::int32_t>(std::max(n >> (level - 1), 1u)), to = static_cast<std::int32_t>(std::max(n >> level, 1u));
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
      blit.srcOffsets[1] = {from, from, 1};
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
      blit.dstOffsets[1] = {to, to, 1};
      vkCmdBlitImage(commands, heights_.image, VK_IMAGE_LAYOUT_GENERAL, heights_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
    }
    memoryBarrier(commands, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                  VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    retire(staging);
    heightMap_ = water.ground;
    heightMapAddress_ = map;
  }
  hasHeights_ = map && map == heightMapAddress_;
  setHeightMap(frame, hasHeights_ ? heights_.view : none_.view);

  WaterData data{};
  float speed = glm::length(water.wind);
  glm::vec2 way = speed > 1e-3f ? water.wind / speed : glm::vec2(1.0f, 0.0f);
  auto waveTime = static_cast<float>(std::fmod(static_cast<double>(water.time), kWaveRepeat));
  data.surface = glm::vec4(water.level, waveTime, kMovingReach, kSideways);
  data.absorption = glm::vec4(water.absorption, 0.0f);
  data.scattering = glm::vec4(water.scattering, 0.0f);
  if (hasHeights_) data.ground = glm::vec4(map->corner, map->size, static_cast<float>(map->resolution));
  // The rings follow the camera in steps of their finest spacing, so the surface near it doesn't
  // slide through the waves as it moves.
  data.placement = glm::vec4(glm::floor(glm::vec2(camera.x, camera.z) / 0.2f) * 0.2f, water.time, 0.0f);
  data.wind = glm::vec4(way, speed, water.fetch);
  glm::vec3 peak = spectrumPeak(speed, water.fetch);
  float mainWave = 2.0f * std::numbers::pi_v<float> / peak.z;
  float largest = std::clamp(mainWave * kMainWavesAcross, kSmallestLargest, kBiggestLargest);
  glm::vec3 sizes = glm::vec3(kPatchShares[0], kPatchShares[1], kPatchShares[2]) * largest;
  data.sizes = glm::vec4(sizes, 0.0f);
  // Where each patch's waves give way to the next smaller patch's: the largest holds the main waves
  // and those up to nearly twice as short, and each holds at least those 8 to the next one's width,
  // but none holds waves shorter than about three of its own points, which it couldn't draw well.
  constexpr float pi = std::numbers::pi_v<float>;
  auto finest = [&](std::size_t patch) { return 0.7f * pi * static_cast<float>(kWavePoints) / sizes[patch]; };
  float first = std::min(std::max(1.8f * peak.z, 16.0f * pi / sizes[1]), finest(0));
  float second = std::min(std::max(1.8f * first, 16.0f * pi / sizes[2]), finest(1));
  data.bands = glm::vec4(first, second, 0.0f, 0.0f);
  data.peak = glm::vec4(peak, water.waveHeight());
  // Gusts vary the water most in light airs, where they draw cat's paws across a calm; the slopes
  // finer than the smallest patch add a little roughness, more the stronger the wind.
  float calm = std::clamp(1.0f - speed / 8.0f, 0.0f, 1.0f);
  data.gusts = glm::vec4(0.25f + 0.45f * calm, 40.0f, 0.6f, 0.0003f + 0.0003f * speed);
  // The debug switches: what's switched off adds nothing. A patch switched off has no waves in its
  // spectrum, and with the small ripples go the slopes finer than them.
  const Water::Debug& debug = water.debug;
  float patchesShown = 0.0f;
  for (std::size_t patch = 0; patch < kPatches; ++patch) patchesShown += debug.patches[patch] ? static_cast<float>(1u << patch) : 0.0f;
  if (!debug.sideways) data.surface.w = 0.0f;
  if (!debug.gusts) data.gusts.x = 0.0f;
  if (!debug.patches[2]) data.gusts.w = 0.0f;
  data.debug = glm::vec4(static_cast<float>(debug.view), patchesShown, debug.foam ? 1.0f : 0.0f, debug.lean ? 1.0f : 0.0f);
  // The water as it is draws with its own shaders, which work none of the debug choices out.
  debugDraw_ = debug.view != Water::Debug::View::Lit || !debug.lean || !debug.foam;
  if (debugDraw_ && pipeline_ && !debugPipeline_) debugPipeline_ = createPipeline("vertexDebug", "fragmentDebug");

  glm::vec4 spectrumFor(water.wind, water.fetch, patchesShown);
  bool newSpectrum = spectrumFor != spectrumFor_;
  spectrumFor_ = spectrumFor;
  // The foam moves on by the water's own time; a jump back or far ahead grows it afresh.
  float seconds = water.time - foamTime_;
  if (foamTime_ < 0.0f || seconds < 0.0f || seconds > 1.0f) seconds = -1.0f;
  foamTime_ = std::max(water.time, 0.0f);
  // Whitecaps: crests of the main patch break below a squeeze set for the share of sea foam covers
  // at this wind; foam spreads a little faster the longer the main waves, and from about 12 m/s is
  // drawn out in streaks along the wind, as the Beaufort scale has it from force 7.
  const Water::Whitecaps& caps = water.whitecaps;
  float fade = std::max(caps.fade, 0.1f);
  data.foam = glm::vec4(0.0f, fade, breaksBelow(speed, peak, 2.0f * pi / sizes[0], first, caps.amount, fade),
                        std::clamp(0.025f * mainWave, 0.1f, 2.0f));
  data.foamLook = glm::vec4(caps.albedo, caps.glow, std::clamp((speed - 12.0f) / 8.0f, 0.0f, 1.0f), water.crestLight);
  glm::vec3 glow = caps.glowColor.x < 0.0f ? glm::exp(-water.absorption * 0.6f) : caps.glowColor;
  data.foamGlow = glm::vec4(glow, 0.0f);
  if (!debug.foam) data.foamLook.y = 0.0f;
  // The GPU reads the data only once the frame is submitted, so it's written after recording the
  // waves, which decides which foam picture ends up the newest.
  recordWaves(commands, frame, newSpectrum, waveTime, seconds);
  data.foam.x = static_cast<float>(newestFoam_);
  std::memcpy(data_[frame].mapped, &data, sizeof(data));
  vmaFlushAllocation(gpu_.allocator(), data_[frame].allocation, 0, VK_WHOLE_SIZE);
}

std::uint64_t WaterRenderer::draw(VkCommandBuffer commands, std::uint32_t frame, VkDescriptorSet frameSet) {
  if (!pipeline_) return 0;
  frame %= kFramesInFlight;
  VkDescriptorSet sets[] = {frameSet, sets_[frame]};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, debugDraw_ ? debugPipeline_ : pipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 2, sets, 0, nullptr);
  VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(commands, 0, 1, &vertices_.buffer, &offset);
  vkCmdBindIndexBuffer(commands, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
  vkCmdDrawIndexed(commands, indexCount_, 1, 0, 0, 0);
  return indexCount_ / 3;
}

VkPipeline WaterRenderer::createPipeline(const char* vertex, const char* fragment) {
  VkDevice device = gpu_.device();
  VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  moduleInfo.codeSize = shader_.size() * sizeof(std::uint32_t);
  moduleInfo.pCode = shader_.data();
  VkShaderModule module;
  check(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "Loading shaders");
  VkPipelineShaderStageCreateInfo stages[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module, vertex, nullptr},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module, fragment, nullptr},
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
  depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;  // depth is reversed: nearer is greater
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
  VkPipeline pipeline;
  check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "Creating the water pipeline");
  vkDestroyShaderModule(device, module, nullptr);
  return pipeline;
}

}  // namespace archipelago::render
