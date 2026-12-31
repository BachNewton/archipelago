#pragma once

#include <archipelago/render/scene.hpp>

#include "render/gpu.hpp"
#include "render/resources.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace archipelago::render {

// The water of the last stretch before land (see shore_data.slang): shallow water flowing over the
// ground's heights, worked out on the GPU (shore.slang) in two squares of points that follow the
// camera, with the foam it leaves, how lately the ground was under it and how high it reached. The
// water and the ground draw from its pictures, which sit in the scene's frame data.
//
// It's worked out only while there's ground within the squares shallow enough to matter, and its
// pictures are made the first time there is: a scene with no shore near pays nothing for it.
class Shore {
 public:
  static constexpr std::uint32_t kFramesInFlight = 2;
  // Its share of the scene's frame data: its data, the surface, what the water leaves, the two
  // carried patterns, the foam's pattern and the ground's heights, from this binding on.
  static constexpr std::uint32_t kFirstBinding = 7;
  static constexpr std::uint32_t kBindings = 6;

  // The sea the squares are held to offshore.
  struct Sea {
    float patch;       // the largest wave patch's size, meters
    float frequency;   // the main waves', radians a second
    float wavenumber;  // the main waves', in deep water
    float height;      // the waves' height
  };

  // `displacement` is the waves' picture of how far their points move, read with `waveSampler`;
  // `noHeights` stands in for the ground's heights where there are none, read with `heightSampler`.
  Shore(Gpu& gpu, VkImageView displacement, VkSampler waveSampler, VkImageView noHeights, VkSampler heightSampler);
  ~Shore();
  Shore(const Shore&) = delete;
  Shore& operator=(const Shore&) = delete;

  // Puts its pictures in the scene's frame data, one set for each frame in flight.
  void attach(std::span<const VkDescriptorSet> frameSets);

  // Before a frame's waves are worked out: where the squares are for this camera, and whether
  // there's shore in them. `heights` is the ground's heights on the GPU, for `water.ground`;
  // `afresh` starts the water again from the sea's own waves, as after a jump in time.
  void prepare(std::uint32_t frame, const Water& water, glm::vec3 camera, const Sea& sea, VkImageView heights, bool afresh);
  // Records moving the squares' water on by `seconds`, once the waves are worked out for the time
  // it comes to. May be called several times a frame.
  void advance(VkCommandBuffer commands, float seconds);
  // Records what follows a frame's last advance: the pictures' smaller copies.
  void settle(VkCommandBuffer commands);
  // For a frame with no water: nothing is worked out, and the ground draws as if there were none.
  void rest(std::uint32_t frame);

  void reloadShader(std::span<const std::uint32_t> spirv);

 private:
  static constexpr std::uint32_t kLevels = 2;

  void createPictures(bool whole);
  void destroyPictures();
  void createPipelines(std::span<const std::uint32_t> spirv);
  void destroyPipelines();
  void writeSets();
  void setHeights(std::uint32_t frame, VkImageView view);
  bool shoreWithin(const HeightMap& map, glm::vec2 middle, float halfSize, float above, float& deepest) const;

  Gpu& gpu_;
  VkImageView displacement_;
  VkSampler waveSampler_;
  VkImageView noHeights_;
  VkSampler heightSampler_;
  VkSampler sampler_ = VK_NULL_HANDLE;  // the squares' pictures repeat, each column keeping its place

  // The pictures (see shore.slang): one layer a square. Until there's first a shore they're a
  // single point each, there only so the shaders that read them have something bound.
  bool whole_ = false;
  GpuImage columns_, crossing_, bed_, left_, leftNext_, carried_, carriedNext_, surface_, sea_, lace_;
  VkImageView leftStore_ = VK_NULL_HANDLE, surfaceStore_ = VK_NULL_HANDLE, laceStore_ = VK_NULL_HANDLE;  // their full size alone, for writing
  bool fresh_ = true;  // the pictures are just made, with the foam's pattern still to work out

  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kFramesInFlight> sets_{};
  std::array<GpuBuffer, kFramesInFlight> data_;
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline flowPipeline_ = VK_NULL_HANDLE, fillPipeline_ = VK_NULL_HANDLE, placePipeline_ = VK_NULL_HANDLE, seaPipeline_ = VK_NULL_HANDLE,
             carryPipeline_ = VK_NULL_HANDLE, settlePipeline_ = VK_NULL_HANDLE, lacePipeline_ = VK_NULL_HANDLE;
  std::vector<VkDescriptorSet> frameSets_;
  std::array<VkImageView, kFramesInFlight> boundHeights_{};  // the heights each frame's sets point at

  // The ground's heights as the CPU has them, for telling whether there's shore near: the highest
  // ground in each tile of a coarse grid over the map.
  const HeightMap* mapAddress_ = nullptr;
  std::weak_ptr<const HeightMap> map_;
  std::vector<float> highest_, lowest_;
  std::uint32_t tiles_ = 0;

  // This frame's squares, and what the last advance left.
  struct Square {
    glm::vec2 middle{0.0f};
    glm::vec2 before{0.0f};  // where its middle was when it was last worked out
    bool active = false;
    bool worked = false;     // it has been worked out since it last started afresh
    bool place = true;       // the ground under it is to be read again
    float fastest = 0.0f;    // how fast a wave runs in it
  };
  std::array<Square, kLevels> squares_;
  std::uint32_t frame_ = 0;       // this frame's share of the per-frame data
  std::uint32_t count_ = 0;       // frames, for what's random
  bool afresh_ = true;            // the sea's flow starts afresh at the next advance
  bool advanced_ = false;         // the squares moved on this frame
  double clock_ = 0.0;            // seconds the water has moved on, for the carried patterns
  glm::vec4 placedFor_{-1.0f};    // what the ground under the squares was last read for
  float limit_ = 9.0f;            // how fast the sea's main waves run in deep water
  float flow_ = 1.0f;             // about the fastest the water itself runs in these waves
  struct Data {
    glm::vec4 levels[kLevels];
    glm::vec4 sea;
    glm::vec4 waves;
    glm::vec4 hold;
    glm::vec4 carried;
    glm::vec4 map;
  } current_{};
};

}  // namespace archipelago::render
