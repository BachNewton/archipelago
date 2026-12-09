#pragma once

#include <archipelago/render/scene.hpp>

#include "render/atmosphere.hpp"
#include "render/finish.hpp"
#include "render/gpu.hpp"
#include "render/resources.hpp"
#include "render/water.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace archipelago::render {

struct Pixels {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> rgba;  // sRGB, row by row from the top
};

// Draws a Scene into an image of its own. A window then copies that image to the screen, and
// a headless run copies it back to memory, so both see exactly the same picture. The scene is
// drawn into a picture whose light can be brighter than a screen shows, then finished into the
// image: exposed and rolled off with an atmosphere, as it is without one.
class Renderer {
 public:
  static constexpr std::uint32_t kFramesInFlight = 2;

  // A scene renderer draws the 3D scene; an interface-only one just clears to the scene's sky
  // color, for an app that's only UI, and sets up nothing for 3D.
  enum class Mode { Scene, InterfaceOnly };

  Renderer(Gpu& gpu, VkFormat colorFormat, VkExtent2D size, Mode mode = Mode::Scene);
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  VkExtent2D size() const { return size_; }
  void resize(VkExtent2D size);

  // Draws over the finished 3D picture, such as the UI. It records into a rendering pass on the
  // picture itself, with the viewport and scissor covering it.
  using Overlay = std::function<void(VkCommandBuffer)>;

  // How long since the last frame drawn, which the exposure adapts over; a recording's frames are
  // evenly apart, so its exposure adapts the same way every run.
  void setFrameSeconds(float seconds) { frameSeconds_ = seconds; }

  // Records drawing `scene`, then `overlay` if given. Afterwards image() holds the picture, ready
  // to be copied from (VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL). `frame` picks this frame's share of
  // per-frame data.
  void record(VkCommandBuffer commands, std::uint32_t frame, const Scene& scene, const Overlay& overlay = {});
  VkImage image() const { return resolved_.image; }

  // The shadow map's size, in texels on each side.
  static constexpr std::uint32_t kShadowMapSize = 4096;

  // Where the sun's shadows are worked out: a square across the sunlight that moves with the
  // camera, holding everything within the scene's shadow distance of it whichever way it turns.
  // Shapes within half its width of its middle, along the sunlight, have shadows cast on them;
  // anything up to a kilometer further toward the sun casts them too.
  struct ShadowArea {
    glm::vec3 center;
    glm::vec3 right, up, toSun;  // its directions: across, up and toward the sun
    float halfSize;              // half its width, in meters
    float texel;                 // one texel's width, in meters
  };
  static ShadowArea shadowArea(const Scene& scene, float aspect);
  // Toward what casts the shadows: the sun, or with an atmosphere, the moon while the sun is down
  // and the moon up.
  static glm::vec3 shadowCaster(const Scene& scene);

  // Replaces one of the scene's shaders ("lit", "sky", "water", "atmosphere" or "finish") with a
  // recompiled one. Waits for the GPU to be idle.
  void reloadShader(std::string_view name, std::span<const std::uint32_t> spirv);

  // The work one frame asks of the GPU, counted rather than timed: the same frame counts exactly
  // the same every run on the same GPU and driver, however busy the machine is, so two versions of
  // a scene can be compared without timing either.
  struct Work {
    struct Pass {
      const char* name;
      std::uint32_t draws = 0;      // draw calls
      std::uint32_t shapes = 0;     // shapes drawn, of every draw
      std::uint64_t triangles = 0;  // triangles sent to the GPU
      // How often its shaders ran: once per corner of a triangle, and once per pixel a triangle
      // covered (after anything nearer was drawn, early depth testing may skip some). Zero where the
      // GPU can't count them, or for a pass that didn't happen.
      std::uint64_t vertexRuns = 0;
      std::uint64_t pixelRuns = 0;
      bool happened = false;
    };
    // The sun's shadows, the scene's shapes, the sky behind them, the water over them, finishing
    // the picture, and the interface over it.
    std::array<Pass, 6> passes{Pass{"shadows"}, Pass{"shapes"}, Pass{"sky"}, Pass{"water"}, Pass{"finish"}, Pass{"interface"}};
    bool shaderRunsCounted = false;
    std::uint64_t textureBytes = 0;  // the textures' GPU copies, with their smaller versions
    std::uint64_t meshBytes = 0;     // the meshes' GPU copies
    std::uint64_t gpuBytes = 0;      // all the GPU memory the app has in use
  };

  // Draws `scene` and reads the picture back.
  Pixels capture(const Scene& scene, const Overlay& overlay = {});
  // Draws `scene` and waits for the GPU to finish, without reading the picture back; with `work`,
  // also counts the frame's work into it.
  void drawAndWait(const Scene& scene, const Overlay& overlay = {}, Work* work = nullptr);

 private:
  // A mesh's copy on the GPU, kept while the mesh exists.
  struct GpuMesh {
    std::weak_ptr<const Mesh> mesh;
    GpuBuffer vertices;
    GpuBuffer influences;  // zeros for a mesh that doesn't bend
    GpuBuffer colors;      // white for a mesh without its own
    GpuBuffer indices;
    std::uint32_t indexCount = 0;
  };
  // A texture's copy on the GPU, with its smaller versions for distant surfaces.
  struct GpuTexture {
    std::weak_ptr<const Texture> texture;
    GpuImage image;
    VkDeviceSize bytes = 0;
  };
  // A material's pictures, as the shaders see them.
  struct GpuMaterial {
    std::weak_ptr<const Material> material;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
  };
  // GPU resources no longer used, freed once no frame in flight can still be using them.
  struct Retired {
    std::uint64_t at;  // the recording they were retired at
    std::vector<GpuBuffer> buffers;
    GpuImage image;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
  };

  void createTargets();
  void destroyTargets();
  void createFrameData();
  void createMaterials();
  void createShadowMap();
  void createRockNoise();
  void createLitPipelines(std::span<const std::uint32_t> spirv);
  void createSkyPipeline(std::span<const std::uint32_t> spirv);
  void destroyLitPipelines();
  enum class PipelineKind { Lit, LitCutout, Sky, Shadow, ShadowCutout };
  VkPipeline createPipeline(std::span<const std::uint32_t> spirv, VkPipelineLayout layout, PipelineKind kind);
  GpuMesh upload(const Mesh& mesh);
  GpuImage upload(VkCommandBuffer commands, const Texture& texture);
  const GpuMesh& gpuMesh(const std::shared_ptr<const Mesh>& mesh);
  const GpuTexture& gpuTexture(VkCommandBuffer commands, const std::shared_ptr<const Texture>& texture);
  const GpuMaterial& gpuMaterial(VkCommandBuffer commands, const std::shared_ptr<const Material>& material);
  void retire(Retired resources);
  void release(Retired& resources);
  void retireUnused();

  void recordInterfaceOnly(VkCommandBuffer commands, const Scene& scene, const Overlay& overlay);

  Gpu& gpu_;
  Mode mode_;
  VkFormat colorFormat_;
  VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
  VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
  VkExtent2D size_;

  // The scene is drawn into hdr_ (through multisampled_ when multisampling, averaged into hdr_),
  // in light that can be brighter than a screen shows, then finished into resolved_.
  VkFormat hdrFormat_ = VK_FORMAT_R16G16B16A16_SFLOAT;
  GpuImage multisampled_;
  GpuImage hdr_;
  GpuImage resolved_;
  GpuImage depth_;
  std::unique_ptr<Atmosphere> atmosphere_;
  std::unique_ptr<Finish> finish_;
  std::unique_ptr<WaterRenderer> water_;
  float frameSeconds_ = 1.0f / 60.0f;
  bool settled_ = false;  // whether the exposure has settled on an atmosphere since the last frame without one

  VkDescriptorSetLayout frameLayout_ = VK_NULL_HANDLE;
  VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kFramesInFlight> frameSets_{};
  std::array<GpuBuffer, kFramesInFlight> frameData_;
  std::array<GpuBuffer, kFramesInFlight> poses_;  // every posed model's bone matrices, grown as needed
  VkDescriptorSetLayout materialLayout_ = VK_NULL_HANDLE;
  std::vector<VkDescriptorPool> materialPools_;  // more are added as materials fill them
  VkSampler materialSampler_ = VK_NULL_HANDLE;
  VkPipelineLayout litLayout_ = VK_NULL_HANDLE;
  VkPipeline litPipeline_ = VK_NULL_HANDLE;
  VkPipeline litCutoutPipeline_ = VK_NULL_HANDLE;
  VkPipelineLayout skyLayout_ = VK_NULL_HANDLE;
  VkPipeline skyPipeline_ = VK_NULL_HANDLE;
  VkPipeline shadowPipeline_ = VK_NULL_HANDLE;  // these two use the lit layout
  VkPipeline shadowCutoutPipeline_ = VK_NULL_HANDLE;
  GpuImage shadowMap_;
  VkSampler shadowSampler_ = VK_NULL_HANDLE;
  GpuImage rockNoise_;  // 3D, see rock_noise.hpp
  VkSampler rockSampler_ = VK_NULL_HANDLE;

  std::shared_ptr<const Mesh> cube_;
  std::shared_ptr<const Material> plain_;  // for models without a material: white and smooth
  std::unordered_map<const Mesh*, GpuMesh> meshes_;
  std::unordered_map<const Texture*, GpuTexture> textures_;
  std::unordered_map<const Material*, GpuMaterial> materials_;
  std::vector<Retired> retired_;
  std::uint64_t recordings_ = 0;
  std::array<GpuBuffer, kFramesInFlight> instances_;

  // Counting a frame's work: the frame record() counts into, while capture() asks for it, and a
  // query for each of its passes.
  Work* counting_ = nullptr;
  VkQueryPool workQueries_ = VK_NULL_HANDLE;
};

}  // namespace archipelago::render
