#include "render/shore.hpp"

#include "render/shader_code.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace archipelago::render {
namespace {

constexpr float kGravity = 9.81f;
// Each square's points along a side (kShorePoints in shore_data.slang), the meters between the fine
// square's, and how many times further apart the coarse square's are.
constexpr std::uint32_t kPoints = 512;
constexpr float kSpacing = 0.125f;
constexpr float kWider = 4.0f;
constexpr std::uint32_t kPictureLevels = 10;  // each drawn picture's sizes, down to a single point
// A square's middle moves in steps of this many of its points, so the fine square's points stay on
// the coarse one's.
constexpr float kStride = 8.0f;
// The sea's main waves' flow is kept at the largest wave patch's own points (kWavePoints in
// water_data.slang).
constexpr std::uint32_t kSeaPoints = 256;
// The foam's pattern (kLacePoints in shore_data.slang).
constexpr std::uint32_t kLacePoints = 512;
// In a step a wave crosses at most this share of the way to the next column, and the water itself
// that share; a frame is split into no more than this many steps.
constexpr float kCourant = 0.68f;
constexpr float kFlowShare = 0.45f;
constexpr int kMostSteps = 12;
// The fastest a wave may run in a square, meters a second: the faster, the shorter its steps.
constexpr float kFastest = 12.5f;
// A carried pattern starts afresh after this many seconds.
constexpr float kCarriedSeconds = 2.4f;
// The coarse grid the CPU keeps of the ground's highest points: a tile's width, meters.
constexpr float kTile = 8.0f;

// Matches ShoreStep in shore.slang.
struct ShoreStep {
  std::uint32_t level;
  float seconds;
  std::uint32_t afresh;
  std::uint32_t frame;
  glm::vec2 restart;
  float fastest;
  float swiftest;
  glm::vec4 before;
};

std::uint32_t groups(std::uint32_t size) { return (size + 7) / 8; }

// A square picture of `layers` layers (none: a plain picture), with `levels` sizes of each.
GpuImage createPicture(Gpu& gpu, VkFormat format, std::uint32_t size, std::uint32_t layers, std::uint32_t levels, VkImageUsageFlags usage) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {size, size, 1};
  info.mipLevels = levels;
  info.arrayLayers = std::max(layers, 1u);
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  GpuImage image;
  check(vmaCreateImage(gpu.allocator(), &info, &allocation, &image.image, &image.allocation, nullptr), "Creating the shore's pictures");
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = image.image;
  viewInfo.viewType = layers > 0 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format = format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, std::max(layers, 1u)};
  check(vkCreateImageView(gpu.device(), &viewInfo, nullptr, &image.view), "Creating the shore's picture view");
  return image;
}

// A view of a picture's full size alone, for a compute shader to write.
VkImageView fullSizeView(Gpu& gpu, const GpuImage& image, VkFormat format, std::uint32_t layers) {
  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = image.image;
  viewInfo.viewType = layers > 0 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format = format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, std::max(layers, 1u)};
  VkImageView view;
  check(vkCreateImageView(gpu.device(), &viewInfo, nullptr, &view), "Creating the shore's picture view");
  return view;
}

}  // namespace

Shore::Shore(Gpu& gpu, VkImageView displacement, VkSampler waveSampler, VkImageView noHeights, VkSampler heightSampler)
    : gpu_(gpu), displacement_(displacement), waveSampler_(waveSampler), noHeights_(noHeights), heightSampler_(heightSampler) {
  VkDevice device = gpu_.device();
  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_LINEAR;
  samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.maxLod = static_cast<float>(kPictureLevels);
  samplerInfo.anisotropyEnable = gpu_.anisotropy() > 1.0f ? VK_TRUE : VK_FALSE;
  samplerInfo.maxAnisotropy = gpu_.anisotropy();
  check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_), "Creating the shore's sampler");

  // Its data, ten pictures to write, and six to read.
  constexpr std::uint32_t kStored = 10, kRead = 6;
  VkDescriptorSetLayoutBinding bindings[1 + kStored + kRead];
  bindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  for (std::uint32_t i = 1; i <= kStored; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  for (std::uint32_t i = 1 + kStored; i <= kStored + kRead; ++i) {
    bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  }
  VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layoutInfo.bindingCount = 1 + kStored + kRead;
  layoutInfo.pBindings = bindings;
  check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "Creating the shore's layout");
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kStored * kFramesInFlight},
                                  {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kRead * kFramesInFlight}};
  VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.maxSets = kFramesInFlight;
  poolInfo.poolSizeCount = 3;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "Creating the shore's pool");
  std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
  layouts.fill(layout_);
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = pool_;
  allocateInfo.descriptorSetCount = kFramesInFlight;
  allocateInfo.pSetLayouts = layouts.data();
  check(vkAllocateDescriptorSets(device, &allocateInfo, sets_.data()), "Allocating the shore's sets");
  for (GpuBuffer& data : data_) {
    data = createBuffer(gpu_, sizeof(Data), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    std::memset(data.mapped, 0, sizeof(Data));
    vmaFlushAllocation(gpu_.allocator(), data.allocation, 0, VK_WHOLE_SIZE);
  }

  VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ShoreStep)};
  VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipelineLayoutInfo.setLayoutCount = 1;
  pipelineLayoutInfo.pSetLayouts = &layout_;
  pipelineLayoutInfo.pushConstantRangeCount = 1;
  pipelineLayoutInfo.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "Creating the shore's pipeline layout");
  createPipelines(shaderCode("shore"));
  createPictures(false);
  writeSets();
}

Shore::~Shore() {
  VkDevice device = gpu_.device();
  destroyPipelines();
  destroyPictures();
  if (pipelineLayout_) vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
  if (pool_) vkDestroyDescriptorPool(device, pool_, nullptr);
  if (layout_) vkDestroyDescriptorSetLayout(device, layout_, nullptr);
  if (sampler_) vkDestroySampler(device, sampler_, nullptr);
  for (GpuBuffer& data : data_) destroyBuffer(gpu_, data);
}

void Shore::createPipelines(std::span<const std::uint32_t> spirv) {
  flowPipeline_ = createComputePipeline(gpu_, spirv, "flowMain", pipelineLayout_);
  fillPipeline_ = createComputePipeline(gpu_, spirv, "fillMain", pipelineLayout_);
  placePipeline_ = createComputePipeline(gpu_, spirv, "placeMain", pipelineLayout_);
  seaPipeline_ = createComputePipeline(gpu_, spirv, "seaMain", pipelineLayout_);
  carryPipeline_ = createComputePipeline(gpu_, spirv, "carryMain", pipelineLayout_);
  settlePipeline_ = createComputePipeline(gpu_, spirv, "settleMain", pipelineLayout_);
  lacePipeline_ = createComputePipeline(gpu_, spirv, "laceMain", pipelineLayout_);
}

void Shore::destroyPipelines() {
  for (VkPipeline* pipeline : {&flowPipeline_, &fillPipeline_, &placePipeline_, &seaPipeline_, &carryPipeline_, &settlePipeline_, &lacePipeline_}) {
    if (*pipeline) vkDestroyPipeline(gpu_.device(), *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
}

void Shore::reloadShader(std::span<const std::uint32_t> spirv) {
  vkDeviceWaitIdle(gpu_.device());
  destroyPipelines();
  createPipelines(spirv);
  // Everything starts afresh, the foam's pattern included.
  for (Square& square : squares_) square.worked = false;
  afresh_ = true;
  fresh_ = true;
}

// The pictures: whole once there's first a shore; until then a single point each. Nothing may be
// reading them when they're made again.
void Shore::createPictures(bool whole) {
  destroyPictures();
  constexpr VkFormat fine = VK_FORMAT_R32G32B32A32_SFLOAT, half = VK_FORMAT_R16G16B16A16_SFLOAT;
  constexpr VkImageUsageFlags worked = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  constexpr VkImageUsageFlags drawn = worked | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  std::uint32_t points = whole ? kPoints : 1, levels = whole ? kPictureLevels : 1;
  columns_ = createPicture(gpu_, fine, points, kLevels, 1, worked);
  crossing_ = createPicture(gpu_, fine, points, kLevels, 1, worked);
  bed_ = createPicture(gpu_, half, points, kLevels, 1, worked);
  left_ = createPicture(gpu_, half, points, kLevels, levels, drawn);
  leftNext_ = createPicture(gpu_, half, points, kLevels, 1, worked);
  carried_ = createPicture(gpu_, half, points, kLevels, 1, drawn);
  carriedNext_ = createPicture(gpu_, half, points, kLevels, 1, worked);
  surface_ = createPicture(gpu_, half, points, kLevels, levels, drawn);
  sea_ = createPicture(gpu_, half, whole ? kSeaPoints : 1, 0, 1, drawn);
  lace_ = createPicture(gpu_, half, whole ? kLacePoints : 1, 0, levels, drawn);
  leftStore_ = fullSizeView(gpu_, left_, half, kLevels);
  surfaceStore_ = fullSizeView(gpu_, surface_, half, kLevels);
  laceStore_ = fullSizeView(gpu_, lace_, half, 0);
  // They start clear, laid out for the shaders that write and read them.
  gpu_.submitAndWait([&](VkCommandBuffer commands) {
    VkClearColorValue clear{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    for (const GpuImage* image : {&columns_, &crossing_, &bed_, &left_, &leftNext_, &carried_, &carriedNext_, &surface_, &sea_, &lace_}) {
      imageBarrier(commands, image->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE,
                   VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
      vkCmdClearColorImage(commands, image->image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &range);
    }
  });
  whole_ = whole;
  fresh_ = true;
  for (Square& square : squares_) {
    square.worked = false;
    square.place = true;
  }
  afresh_ = true;
}

void Shore::destroyPictures() {
  VkDevice device = gpu_.device();
  for (VkImageView* view : {&leftStore_, &surfaceStore_, &laceStore_}) {
    if (*view) vkDestroyImageView(device, *view, nullptr);
    *view = VK_NULL_HANDLE;
  }
  for (GpuImage* image : {&columns_, &crossing_, &bed_, &left_, &leftNext_, &carried_, &carriedNext_, &surface_, &sea_, &lace_}) destroyImage(gpu_, *image);
}

// Points the shore's own sets, and the scene's frame data, at the pictures as they are.
void Shore::writeSets() {
  VkDevice device = gpu_.device();
  VkImageView stored[] = {columns_.view, crossing_.view, bed_.view,  leftStore_, leftNext_.view,
                          carried_.view, carriedNext_.view, surfaceStore_, sea_.view,  laceStore_};
  for (std::uint32_t frame = 0; frame < kFramesInFlight; ++frame) {
    VkDescriptorBufferInfo bufferInfo{data_[frame].buffer, 0, sizeof(Data)};
    VkDescriptorImageInfo storedInfo[10];
    VkWriteDescriptorSet writes[16]{};
    writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[frame], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bufferInfo, nullptr};
    for (std::uint32_t i = 0; i < 10; ++i) {
      storedInfo[i] = {VK_NULL_HANDLE, stored[i], VK_IMAGE_LAYOUT_GENERAL};
      writes[1 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[frame], 1 + i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &storedInfo[i], nullptr, nullptr};
    }
    // Read: the waves' points, the sea's flow, what the water left, the carried patterns and the surface.
    VkDescriptorImageInfo readInfo[5] = {{waveSampler_, displacement_, VK_IMAGE_LAYOUT_GENERAL},
                                         {waveSampler_, sea_.view, VK_IMAGE_LAYOUT_GENERAL},
                                         {sampler_, leftStore_, VK_IMAGE_LAYOUT_GENERAL},
                                         {sampler_, carried_.view, VK_IMAGE_LAYOUT_GENERAL},
                                         {sampler_, surfaceStore_, VK_IMAGE_LAYOUT_GENERAL}};
    for (std::uint32_t i = 0; i < 5; ++i) {
      writes[11 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[frame], 12 + i, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &readInfo[i], nullptr, nullptr};
    }
    vkUpdateDescriptorSets(device, 16, writes, 0, nullptr);
    boundHeights_[frame] = VK_NULL_HANDLE;
    setHeights(frame, noHeights_);
  }
  // The scene's frame data: its data, the surface, what's left, the patterns carried, and the lace.
  for (std::size_t i = 0; i < frameSets_.size(); ++i) {
    std::uint32_t frame = static_cast<std::uint32_t>(i) % kFramesInFlight;
    VkDescriptorBufferInfo bufferInfo{data_[frame].buffer, 0, sizeof(Data)};
    VkDescriptorImageInfo drawnInfo[4] = {{sampler_, surface_.view, VK_IMAGE_LAYOUT_GENERAL},
                                          {sampler_, left_.view, VK_IMAGE_LAYOUT_GENERAL},
                                          {sampler_, carried_.view, VK_IMAGE_LAYOUT_GENERAL},
                                          {sampler_, lace_.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[5]{};
    writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSets_[i], kFirstBinding, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bufferInfo, nullptr};
    for (std::uint32_t j = 0; j < 4; ++j) {
      writes[1 + j] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSets_[i], kFirstBinding + 1 + j, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &drawnInfo[j], nullptr, nullptr};
    }
    vkUpdateDescriptorSets(device, 5, writes, 0, nullptr);
  }
}

void Shore::attach(std::span<const VkDescriptorSet> frameSets) {
  frameSets_.assign(frameSets.begin(), frameSets.end());
  writeSets();
}

void Shore::setHeights(std::uint32_t frame, VkImageView view) {
  if (boundHeights_[frame] == view) return;
  VkDescriptorImageInfo info{heightSampler_, view, VK_IMAGE_LAYOUT_GENERAL};
  VkWriteDescriptorSet writes[2]{};
  writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[frame], 11, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
  std::uint32_t count = 1;
  if (frame < frameSets_.size()) {
    writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frameSets_[frame], kFirstBinding + 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
    count = 2;
  }
  vkUpdateDescriptorSets(gpu_.device(), count, writes, 0, nullptr);
  boundHeights_[frame] = view;
}

// Whether any ground within a square stands above a height: from the coarse grid of the map's
// highest points. `deepest` is given the lowest ground within the square.
bool Shore::shoreWithin(const HeightMap& map, glm::vec2 middle, float halfSize, float above, float& deepest) const {
  deepest = 1.0e9f;
  if (tiles_ == 0) return false;
  float tile = map.size / static_cast<float>(tiles_);
  glm::vec2 low = (middle - halfSize - map.corner) / tile, high = (middle + halfSize - map.corner) / tile;
  auto first = [&](float v) { return static_cast<int>(std::clamp(std::floor(v), 0.0f, static_cast<float>(tiles_ - 1))); };
  if (high.x < 0.0f || high.y < 0.0f || low.x >= static_cast<float>(tiles_) || low.y >= static_cast<float>(tiles_)) return false;
  bool found = false;
  for (int z = first(low.y); z <= first(high.y); ++z) {
    for (int x = first(low.x); x <= first(high.x); ++x) {
      std::size_t index = static_cast<std::size_t>(z) * tiles_ + static_cast<std::size_t>(x);
      found = found || highest_[index] > above;
      deepest = std::min(deepest, lowest_[index]);
    }
  }
  return found;
}

void Shore::prepare(std::uint32_t frame, const Water& water, glm::vec3 camera, const Sea& sea, VkImageView heights, bool afresh) {
  frame_ = frame % kFramesInFlight;
  ++count_;
  const HeightMap* map = water.ground.get();
  bool ground = water.debug.shore && map && heights != VK_NULL_HANDLE && map->resolution > 1 && map->size > 0.0f &&
                map->heights.size() >= std::size_t{map->resolution} * map->resolution;
  if (ground && (map != mapAddress_ || map_.lock() != water.ground)) {
    // A new map: its highest points, tile by tile.
    tiles_ = std::max(1u, static_cast<std::uint32_t>(std::ceil(map->size / kTile)));
    highest_.assign(std::size_t{tiles_} * tiles_, -1.0e9f);
    lowest_.assign(std::size_t{tiles_} * tiles_, 1.0e9f);
    float perPoint = static_cast<float>(tiles_) / static_cast<float>(map->resolution);
    for (std::uint32_t row = 0; row < map->resolution; ++row) {
      auto tileRow = std::min(static_cast<std::uint32_t>(static_cast<float>(row) * perPoint), tiles_ - 1);
      for (std::uint32_t column = 0; column < map->resolution; ++column) {
        auto tileColumn = std::min(static_cast<std::uint32_t>(static_cast<float>(column) * perPoint), tiles_ - 1);
        std::size_t tile = std::size_t{tileRow} * tiles_ + tileColumn;
        float height = map->heights[std::size_t{row} * map->resolution + column];
        highest_[tile] = std::max(highest_[tile], height);
        lowest_[tile] = std::min(lowest_[tile], height);
      }
    }
    mapAddress_ = map;
    map_ = water.ground;
    for (Square& square : squares_) {
      square.worked = false;
      square.place = true;
    }
  }
  if (!ground) {
    mapAddress_ = nullptr;
    map_.reset();
  }

  Data data{};
  float wavelength = 2.0f * std::numbers::pi_v<float> / std::max(sea.wavenumber, 1e-3f);
  limit_ = std::max(kGravity / std::max(sea.frequency, 0.1f), 1.5f);
  flow_ = std::max(1.2f * std::sqrt(kGravity * sea.height), 1.0f);
  data.sea = glm::vec4(water.level, sea.height, 0.3f * sea.height + 0.03f, static_cast<float>(std::fmod(static_cast<double>(water.time), 3600.0)));
  data.waves = glm::vec4(sea.patch, sea.frequency, std::min(sea.wavenumber, 2.0f), 0.0f);
  data.hold = glm::vec4(std::max(2.0f * sea.height, 0.35f), std::max(3.5f * sea.height, 0.7f), std::clamp(0.2f * wavelength, 3.0f, 15.0f), 0.5f);
  data.carried = glm::vec4(kCarriedSeconds, static_cast<float>(std::fmod(clock_ / kCarriedSeconds, 1.0)), 0.0f, 0.0f);
  if (ground) data.map = glm::vec4(map->corner, map->size, static_cast<float>(map->resolution));
  // The ground under the squares is read again when the sea it's judged against changes.
  glm::vec4 placedFor(data.hold.x, data.hold.z, water.level, ground ? 1.0f : 0.0f);
  bool replace = placedFor != placedFor_;
  placedFor_ = placedFor;
  // The coarse square first: the fine one is worked out only inside it.
  for (int level = kLevels - 1; level >= 0; --level) {
    Square& square = squares_[static_cast<std::size_t>(level)];
    float spacing = kSpacing * std::pow(kWider, static_cast<float>(level));
    float stride = kStride * spacing;
    glm::vec2 middle = glm::round(glm::vec2(camera.x, camera.z) / stride) * stride;
    float deepest = 0.0f;
    bool active = ground && shoreWithin(*map, middle, 0.5f * static_cast<float>(kPoints) * spacing, water.level - data.hold.y, deepest) &&
                  (level == kLevels - 1 || squares_[kLevels - 1].active);
    // How fast a wave runs in the square: where some of it is deep enough to be held to the sea's
    // waves, as fast as they do; all in the shallows, only as fast as over its deepest water.
    float deep = std::max(water.level - deepest, 0.1f), k = data.waves.z;
    square.fastest = deep > data.hold.x ? limit_ : std::sqrt(kGravity * std::tanh(k * deep) / k);
    if (!active || afresh) square.worked = false;
    if (active && (middle != square.middle || replace)) square.place = true;
    square.active = active;
    square.middle = middle;
    data.levels[level] = glm::vec4(middle, spacing, active ? 1.0f : 0.0f);
  }
  if (afresh) afresh_ = true;
  if (squares_[kLevels - 1].active && !whole_) {
    vkDeviceWaitIdle(gpu_.device());
    createPictures(true);
    writeSets();
  }
  setHeights(frame_, ground ? heights : noHeights_);
  current_ = data;
  advanced_ = false;
}

void Shore::rest(std::uint32_t frame) {
  frame_ = frame % kFramesInFlight;
  for (Square& square : squares_) {
    square.active = false;
    square.worked = false;
  }
  current_ = Data{};
  std::memcpy(data_[frame_].mapped, &current_, sizeof(current_));
  vmaFlushAllocation(gpu_.allocator(), data_[frame_].allocation, 0, VK_WHOLE_SIZE);
}

void Shore::advance(VkCommandBuffer commands, float seconds) {
  if (!whole_ || !squares_[kLevels - 1].active) return;
  constexpr VkPipelineStageFlags2 compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_BLIT_BIT;
  constexpr VkPipelineStageFlags2 drawing = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
  constexpr VkAccessFlags2 storage = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  bool pending = afresh_;
  for (const Square& square : squares_) pending = pending || (square.active && (!square.worked || square.place));
  if (seconds <= 0.0f && !pending && !fresh_) return;
  VkDescriptorSet set = sets_[frame_];
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &set, 0, nullptr);
  auto wait = [&] {
    memoryBarrier(commands, compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, compute, storage | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
  };
  ShoreStep step{};
  step.frame = count_;
  auto run = [&](VkPipeline pipeline, std::uint32_t points) {
    vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(step), &step);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdDispatch(commands, groups(points), groups(points), 1);
    wait();
  };
  if (fresh_) {
    // The foam's pattern, worked out once the pictures are made, with its smaller copies.
    vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(step), &step);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, lacePipeline_);
    vkCmdDispatch(commands, groups(kLacePoints), groups(kLacePoints), 1);
    memoryBarrier(commands, compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    for (std::uint32_t level = 1; level < kPictureLevels; ++level) {
      auto from = static_cast<std::int32_t>(kLacePoints >> (level - 1)), to = static_cast<std::int32_t>(kLacePoints >> level);
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
      blit.srcOffsets[1] = {from, from, 1};
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
      blit.dstOffsets[1] = {to, to, 1};
      vkCmdBlitImage(commands, lace_.image, VK_IMAGE_LAYOUT_GENERAL, lace_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
      memoryBarrier(commands, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    fresh_ = false;
  }
  // The waves' pictures were just written, and the last frame may still be drawing from the shore's.
  memoryBarrier(commands, compute | transfer | drawing,
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, compute,
                storage | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

  // The carried patterns: each starts afresh when its turn comes round.
  float seconds0 = std::max(seconds, 0.0f);
  double through = std::fmod(clock_ / kCarriedSeconds, 1.0), next = std::fmod((clock_ + seconds0) / kCarriedSeconds, 1.0);
  glm::vec2 restart(next < through ? 1.0f : 0.0f, std::fmod(next + 0.5, 1.0) < std::fmod(through + 0.5, 1.0) ? 1.0f : 0.0f);
  clock_ += seconds0;
  current_.carried.y = static_cast<float>(next);

  step.level = 0;
  step.seconds = seconds0;
  step.afresh = afresh_ ? 1u : 0u;
  run(seaPipeline_, kSeaPoints);
  afresh_ = false;
  for (int level = kLevels - 1; level >= 0; --level) {
    Square& square = squares_[static_cast<std::size_t>(level)];
    if (!square.active) continue;
    float spacing = kSpacing * std::pow(kWider, static_cast<float>(level));
    step.level = static_cast<std::uint32_t>(level);
    step.afresh = square.worked ? 0u : 1u;
    step.before = glm::vec4(square.before, square.worked ? 1.0f : 0.0f, 0.0f);
    step.restart = restart;
    step.fastest = std::min({limit_, kFastest, std::max(square.fastest, 3.0f)});
    step.swiftest = flow_;
    ShoreStep first = step;
    if (square.place) {
      run(placePipeline_, kPoints);
      square.place = false;
    }
    // As many steps as keep a wave, and the water itself, from crossing more than their share of a
    // column in one; a frame too long for that many moves the water on by less.
    float longest = std::min(kCourant * spacing / step.fastest, kFlowShare * spacing / flow_);
    // A frame only a little too long for its steps isn't given another: the water moves on by less.
    int steps = std::clamp(static_cast<int>(std::ceil(seconds0 / longest - 0.15f)), 1, kMostSteps);
    step.seconds = std::min(seconds0 / static_cast<float>(steps), longest);
    for (int i = 0; i < steps; ++i) {
      run(flowPipeline_, kPoints);
      run(fillPipeline_, kPoints);
      // From here on every column is in its square.
      step.afresh = 0;
      step.before = glm::vec4(square.middle, 1.0f, 0.0f);
    }
    step = first;
    step.seconds = seconds0;
    run(carryPipeline_, kPoints);
    run(settlePipeline_, kPoints);
    square.before = square.middle;
    square.worked = true;
  }
  advanced_ = true;
}

void Shore::settle(VkCommandBuffer commands) {
  if (advanced_ && whole_) {
    constexpr VkPipelineStageFlags2 compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr VkPipelineStageFlags2 transfer = VK_PIPELINE_STAGE_2_BLIT_BIT;
    memoryBarrier(commands, compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (std::uint32_t level = 1; level < kPictureLevels; ++level) {
      auto from = static_cast<std::int32_t>(kPoints >> (level - 1)), to = static_cast<std::int32_t>(kPoints >> level);
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, kLevels};
      blit.srcOffsets[1] = {from, from, 1};
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, kLevels};
      blit.dstOffsets[1] = {to, to, 1};
      for (const GpuImage* image : {&left_, &surface_}) {
        vkCmdBlitImage(commands, image->image, VK_IMAGE_LAYOUT_GENERAL, image->image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
      }
      memoryBarrier(commands, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    advanced_ = false;
  }
  std::memcpy(data_[frame_].mapped, &current_, sizeof(current_));
  vmaFlushAllocation(gpu_.allocator(), data_[frame_].allocation, 0, VK_WHOLE_SIZE);
}

}  // namespace archipelago::render
