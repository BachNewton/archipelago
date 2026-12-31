#pragma once

#include <archipelago/render/scene.hpp>

#include "render/gpu.hpp"
#include "render/resources.hpp"
#include "render/shore.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace archipelago::render {

// Draws a scene's water (see water.slang): a mesh of rings around the camera, finest near it, its
// waves worked out on the GPU each frame from the wind and fetch (waves.slang), over everything else
// drawn in the scene's rendering pass.
class WaterRenderer {
 public:
  static constexpr std::uint32_t kFramesInFlight = 2;

  struct Target {
    VkFormat color;
    VkFormat depth;
    VkSampleCountFlagBits samples;
  };
  // `frameLayout` is the scene's frame data, which the water reads too.
  WaterRenderer(Gpu& gpu, VkDescriptorSetLayout frameLayout, Target target);
  ~WaterRenderer();
  WaterRenderer(const WaterRenderer&) = delete;
  WaterRenderer& operator=(const WaterRenderer&) = delete;

  // Whether the GPU can draw it: water blends with two outputs, which nearly every desktop GPU can.
  bool available() const { return pipeline_ != VK_NULL_HANDLE; }

  // Records this frame's water data, any new height map's copy to the GPU, and working out its
  // waves, before the rendering pass. `retire` frees what it no longer needs once no frame in
  // flight uses it.
  void prepare(VkCommandBuffer commands, std::uint32_t frame, const Water& water, glm::vec3 camera,
               const std::function<void(GpuBuffer)>& retire);
  // Records drawing it, inside the scene's rendering pass. Returns its triangles.
  std::uint64_t draw(VkCommandBuffer commands, std::uint32_t frame, VkDescriptorSet frameSet);

  // The water of the last stretch before land, which the waves hold to the sea offshore.
  Shore& shore() { return *shore_; }

  void reloadShader(std::span<const std::uint32_t> spirv);
  void reloadWaves(std::span<const std::uint32_t> spirv);
  // Draws into pictures of this many samples a pixel from now on.
  void setSamples(VkSampleCountFlagBits samples);

 private:
  // A pipeline drawing the water with these shaders, from shader_: its surface, only the edges of
  // its triangles, its clumps of white water, or the spilling white water standing on it.
  enum class Drawing : std::uint8_t { Surface, Lines, Clumps, Spill };
  VkPipeline createPipeline(const char* vertex, const char* fragment, Drawing drawing = Drawing::Surface);
  void createWavePipelines(std::span<const std::uint32_t> spirv);
  void destroyWavePipelines();
  void createWaves();
  void createSpill(bool whole);
  void recordWaves(VkCommandBuffer commands, std::uint32_t frame, bool newSpectrum, float time, float seconds, glm::vec2 spillBefore);
  void setHeightMap(std::uint32_t frame, VkImageView view);

  Gpu& gpu_;
  Target target_;
  VkDescriptorSetLayout frameLayout_;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kFramesInFlight> sets_{};
  std::array<GpuBuffer, kFramesInFlight> data_;
  std::array<VkImageView, kFramesInFlight> bound_{};  // the height map each frame's set points at
  VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  // The water drawn with Water::Debug's views and switches, made the first time they're used.
  VkPipeline debugPipeline_ = VK_NULL_HANDLE;
  bool debugDraw_ = false;              // this frame draws with it
  // Over it, the edges of its triangles, for Water::Debug's wireframe.
  VkPipeline linesPipeline_ = VK_NULL_HANDLE;
  bool drawLines_ = false;
  std::vector<std::uint32_t> shader_;  // the water's shaders, compiled
  VkSampler sampler_ = VK_NULL_HANDLE;
  GpuBuffer vertices_, indices_;
  std::uint32_t indexCount_ = 0;

  // The ground's heights on the GPU: the scene's, or none, deep everywhere.
  std::weak_ptr<const HeightMap> heightMap_;
  const HeightMap* heightMapAddress_ = nullptr;
  GpuImage heights_;
  GpuImage none_;
  bool hasHeights_ = false;
  std::vector<GpuImage> oldHeights_;  // freed with the renderer, which rarely sees more than one

  // The waves (waves.slang): each patch's spectrum, the fields transformed between the two
  // working pictures, and the pictures drawn from, each with its smaller averaged copies.
  GpuImage spectrum_, fieldsA_, fieldsB_;
  GpuImage displacement_, slopes_, moments_;
  std::array<GpuImage, 2> foam_;  // taking turns: each frame's foam from the other's
  GpuImage bubbles_;                // the bubble pattern foam is drawn with, worked out once it's made
  std::uint32_t bubbleLayers_ = 0;   // its layers: the pattern and the billowing noise, and what spilling white water adds
  bool bubblesFresh_ = true;        // it's just made, with nothing worked out yet
  std::array<VkImageView, 6> storeViews_{};  // the drawn-from pictures' full size alone, for writing: displacement, slopes, moments, foam, bubbles
  VkSampler waveSampler_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout wavesLayout_ = VK_NULL_HANDLE;
  VkDescriptorPool wavesPool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kFramesInFlight> wavesSets_{};
  VkPipelineLayout wavesPipelineLayout_ = VK_NULL_HANDLE;
  VkPipeline spectrumPipeline_ = VK_NULL_HANDLE, evolvePipeline_ = VK_NULL_HANDLE, rowsPipeline_ = VK_NULL_HANDLE,
             columnsPipeline_ = VK_NULL_HANDLE, assemblePipeline_ = VK_NULL_HANDLE;
  bool wavesStarted_ = false;    // the pictures have their layout
  glm::vec4 spectrumFor_{-1.0f};  // the wind (x, z) and fetch the spectrum was made for
  VkPipeline foamPipeline_ = VK_NULL_HANDLE, bubblesPipeline_ = VK_NULL_HANDLE, clumpsPipeline_ = VK_NULL_HANDLE;
  GpuBuffer clumps_;                                 // the clumps of white water, moved on by the GPU each frame
  VkPipeline clumpsDrawPipeline_ = VK_NULL_HANDLE;  // they're drawn over the water
  bool drawClumps_ = false;                          // this frame draws them
  std::uint32_t newestFoam_ = 0;  // which foam picture holds the newest foam
  // Spilling white water (waves.slang's spillMain): worked out over squares of the water, in two
  // pictures taking turns as the foam's do, and drawn as layers of a fine mesh of its own, on the water
  // and over it.
  std::array<GpuImage, 2> spill_;
  std::array<VkImageView, 2> spillStoreViews_{};  // their full size alone, for writing
  VkPipeline spillPipeline_ = VK_NULL_HANDLE;
  VkPipeline tornPipeline_ = VK_NULL_HANDLE;      // the pattern its foam is torn into, worked out once
  VkPipeline airbornePipeline_ = VK_NULL_HANDLE;  // its splashes and spray, moved on each step in the clumps' place
  glm::vec2 spillAt_{0.0f};   // the square's middle
  bool spillPlaced_ = false;  // it has one yet
  bool spilling_ = false;     // it's worked out this frame
  bool spillWhole_ = false;   // its pictures and mesh are whole, not the stand-ins from before it's first used
  std::uint32_t spillSquares_ = 1;  // how many squares of it are worked out, each about the last
  bool spillFresh_ = false;   // its pictures are just made, with no layout or contents yet
  GpuBuffer spillVertices_, spillIndices_;
  std::uint32_t spillIndexCount_ = 0;   // the mesh's corners
  VkPipeline spillDrawPipeline_ = VK_NULL_HANDLE;
  VkPipeline curtainDrawPipeline_ = VK_NULL_HANDLE;  // its spray
  VkPipeline airborneDrawPipeline_ = VK_NULL_HANDLE;  // its splashes and spray, drawn in the clumps' place
  bool drawSpill_ = false;  // this frame draws it
  float foamTime_ = -1.0f;        // the water's time the foam was last moved on to; below 0, none yet
  std::unique_ptr<Shore> shore_;
};

}  // namespace archipelago::render
