// A demo of water: a shore in the archipelago off Helsinki, granite and a sandy cove, with the
// camera circling a point near the waterline.

#include "shore.hpp"

#include <archipelago/assets/picture_file.hpp>
#include <archipelago/engine/island.hpp>
#include <archipelago/kits/orbit_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace archipelago::skerry {
namespace {

using namespace input;

// Where the camera circles: the cove's waterline.
constexpr glm::vec3 kTarget{-6.0f, 0.6f, 4.0f};
// Never closer to the ground under it than this, in meters.
constexpr float kCameraClearance = 0.4f;

// The ground's pictures, from Poly Haven: a name, how many meters each picture spans, how much of its
// color to keep (Helsinki's rock is greyer than most of Poly Haven's), and how tall its relief
// stands, in meters.
struct Surface {
  const char* name;
  float size;
  float saturation;
  float relief;
};
constexpr std::array<Surface, 3> kRocks{{{"rock_01", 1.5f, 0.0f, 0.04f}, {"seaside_rock", 2.0f, 0.0f, 0.04f}, {"rock_3", 1.5f, 0.0f, 0.04f}}};
constexpr Surface kBeach{"low_tide_rocks", 2.17f, 0.6f, 0.035f};

// A picture's broad tones taken out, keeping its fine grain: each pixel divided by the picture's
// average around it (a blurred copy, from a 6 by 6 average, smoothly widened back). Laid in
// shifted hexagons, a photographed picture's gentle light and dark areas would land differently in
// each and show the hexagons as a quilt; the ground's broad tones come from the shore's own colors
// instead. `channels` says which of red, green and blue to flatten.
void flatten(render::Texture& picture, int channels, float strength) {
  constexpr std::uint32_t kCells = 6;
  std::uint32_t cellW = picture.width / kCells, cellH = picture.height / kCells;
  if (cellW == 0 || cellH == 0) return;
  std::vector<glm::vec3> cells(kCells * kCells, glm::vec3(0.0f));
  glm::vec3 overall(0.0f);
  for (std::uint32_t y = 0; y < picture.height; ++y) {
    for (std::uint32_t x = 0; x < picture.width; ++x) {
      const std::uint8_t* p = &picture.rgba[(std::size_t{y} * picture.width + x) * 4];
      glm::vec3 c(p[0], p[1], p[2]);
      cells[std::min(y / cellH, kCells - 1) * kCells + std::min(x / cellW, kCells - 1)] += c;
      overall += c;
    }
  }
  float perCell = static_cast<float>(cellW * cellH);
  for (glm::vec3& cell : cells) cell /= perCell;
  overall /= static_cast<float>(picture.width) * static_cast<float>(picture.height);
  for (std::uint32_t y = 0; y < picture.height; ++y) {
    // Where between cell middles the pixel is, wrapping round, as the picture repeats.
    float fy = (static_cast<float>(y) + 0.5f) / static_cast<float>(cellH) - 0.5f;
    int y0 = static_cast<int>(std::floor(fy));
    float ty = fy - static_cast<float>(y0);
    for (std::uint32_t x = 0; x < picture.width; ++x) {
      float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(cellW) - 0.5f;
      int x0 = static_cast<int>(std::floor(fx));
      float tx = fx - static_cast<float>(x0);
      constexpr int n = static_cast<int>(kCells);
      auto cell = [&](int cx, int cy) { return cells[static_cast<std::size_t>(((cy % n + n) % n) * n + ((cx % n + n) % n))]; };
      glm::vec3 around = glm::mix(glm::mix(cell(x0, y0), cell(x0 + 1, y0), tx), glm::mix(cell(x0, y0 + 1), cell(x0 + 1, y0 + 1), tx), ty);
      std::uint8_t* p = &picture.rgba[(std::size_t{y} * picture.width + x) * 4];
      for (int c = 0; c < channels; ++c) {
        float value = static_cast<float>(p[c]);
        float flat = channels == 3 ? value * overall[c] / std::max(around[c], 1.0f) : value - around[c] + overall[c];
        p[c] = static_cast<std::uint8_t>(std::clamp(value + (flat - value) * strength, 0.0f, 255.0f));
      }
    }
  }
}

// A material from a Poly Haven texture's pictures: color, normal map, and the occlusion,
// roughness and height maps packed into the one surface picture the renderer reads, their broad
// tones flattened out (see flatten).
std::shared_ptr<const render::Material> loadSurface(const Cargo& cargo, const Surface& surface) {
  std::string base = std::string("textures/") + surface.name;
  auto material = std::make_shared<render::Material>();
  auto color = assets::loadPicture(cargo.path(base + "_color.jpg"), true);
  for (std::size_t i = 0; i < color->rgba.size(); i += 4) {
    float grey = 0.3f * color->rgba[i] + 0.59f * color->rgba[i + 1] + 0.11f * color->rgba[i + 2];
    for (std::size_t c = 0; c < 3; ++c) {
      color->rgba[i + c] = static_cast<std::uint8_t>(std::clamp(grey + (color->rgba[i + c] - grey) * surface.saturation, 0.0f, 255.0f));
    }
  }
  flatten(*color, 3, 1.0f);
  material->color = color;
  auto normal = assets::loadPicture(cargo.path(base + "_normal.jpg"), false);
  flatten(*normal, 2, 1.0f);
  material->normal = normal;
  auto packed = assets::loadPicture(cargo.path(base + "_occlusion.jpg"), false);
  auto roughness = assets::loadPicture(cargo.path(base + "_rough.jpg"), false);
  auto height = assets::loadPicture(cargo.path(base + "_height.jpg"), false);
  for (std::size_t i = 0; i < packed->rgba.size(); i += 4) {
    // Rock and gravel are matte: no point smoother than that, so neither ever looks glossy.
    packed->rgba[i + 1] = std::max(roughness->rgba[i], static_cast<std::uint8_t>(205));
    packed->rgba[i + 2] = 0;
    packed->rgba[i + 3] = height->rgba[i];
  }
  material->surface = packed;
  material->roughness = 1.0f;
  material->height = surface.relief;
  material->pictureSize = surface.size;
  material->varied = true;
  return material;
}

class Skerry final : public Island {
 public:
  void start(IslandContext& context) override {
    camera_.start(context, {.yaw = -0.3f, .pitch = 0.16f, .distance = 12.0f, .minPitch = -0.1f, .maxPitch = 1.4f,
                            .minDistance = 3.0f, .maxDistance = 90.0f});
    Tuning& tuning = context.tuning();
    tuning.bind("granite.color", graniteColor_);
    tuning.bind("sand.color", sandColor_);
    tuning.bind("look.rock", rockChoice_);
    tuning.bind("water.absorption", absorption_);
    tuning.bind("water.scattering", scattering_);
    tuning.bind("water.wind_speed", windSpeed_);
    tuning.bind("water.wind_angle", windAngle_);
    tuning.bind("place.sea_azimuth", seaAzimuth_);
    // The shore faces the open sea at its azimuth, so north is that far round from the sea's way.
    float turn = glm::radians(seaAzimuth_ - 180.0f);
    clock_.start(context, {.north = glm::vec3(std::sin(turn), 0.0f, std::cos(turn))});
    DebugOptions& debug = context.debug();
    debug.section("Ground");
    debug.slider("Rock: 0 rock_01, 1 seaside, 2 rock_3", rockChoice_, 0.0f, 2.0f, 1.0f);
    quit_ = context.input().addButton("quit", {Key::Escape, ControllerButton::Back});

  }

  void update(IslandContext& context, float seconds) override {
    // The ground's pictures, loaded when first needed and again when tuning picks others.
    auto rock = static_cast<std::size_t>(std::clamp(rockChoice_, 0.0f, 2.0f));
    if (!rockMaterial_ || rock != loadedRock_) {
      boulderMaterial_ = loadSurface(context.cargo(), kRocks[loadedRock_ = rock]);
      // The bedrock's own copy carries its cracks and colors around the cove.
      auto bedrock = std::make_shared<render::Material>(*boulderMaterial_);
      bedrock->overlay = shore_.overlay();
      bedrock->overlayCorner = Shore::kOverlayCorner;
      bedrock->overlaySize = Shore::kOverlaySize;
      bedrock->overlayRelief = Shore::kCrackDepth;
      rockMaterial_ = bedrock;
    }
    if (!beachMaterial_) beachMaterial_ = loadSurface(context.cargo(), kBeach);
    if (context.input().pressed(quit_)) {
      context.quit();
      return;
    }
    camera_.update(context);
    clock_.update(seconds);
    waterTime_ += seconds;
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    camera_.place(scene.camera, kTarget);
    glm::vec3& eye = scene.camera.position;
    eye.y = std::max(eye.y, std::max(shore_.height(eye.x, eye.z), 0.0f) + kCameraClearance);
    scene.camera.nearPlane = 0.1f;
    scene.camera.farPlane = 4000.0f;

    clock_.light(scene);
    scene.shadows = true;
    scene.shadowDistance = 60.0f;

    scene.models.push_back({shore_.rock(), glm::mat4(1.0f), graniteColor_, render::Surface::Plain, rockMaterial_});
    scene.models.push_back({shore_.gravel(), glm::mat4(1.0f), sandColor_, render::Surface::Plain, beachMaterial_});
    scene.models.push_back({shore_.boulders(), glm::mat4(1.0f), graniteColor_, render::Surface::Plain, boulderMaterial_});
    for (const auto& island : shore_.islands()) {
      scene.models.push_back({island, glm::mat4(1.0f), graniteColor_, render::Surface::Plain, boulderMaterial_});
    }
    // The wind blows in from the open sea, toward the shore, a little off straight in.
    float angle = glm::radians(90.0f + windAngle_);
    render::Water water;
    water.time = waterTime_;
    water.wind = glm::vec2(std::cos(angle), std::sin(angle)) * windSpeed_;
    water.absorption = absorption_;
    water.scattering = scattering_;
    water.ground = shore_.heights();
    scene.water = water;
  }

 private:
  Shore shore_;
  kits::OrbitCamera camera_;
  kits::SkyClock clock_;
  ButtonAction quit_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  glm::vec3 graniteColor_{1.45f};
  glm::vec3 sandColor_{1.0f};
  float rockChoice_ = 0.0f;
  std::size_t loadedRock_ = 0;
  std::shared_ptr<const render::Material> rockMaterial_, boulderMaterial_, beachMaterial_;
  // The Gulf's brackish water: its dissolved peat takes the blue, its silt scatters green-brown.
  glm::vec3 absorption_{0.5f, 0.18f, 0.22f};
  glm::vec3 scattering_{0.008f, 0.012f, 0.014f};
  float windSpeed_ = 5.0f;
  float windAngle_ = 15.0f;
  float waterTime_ = 0.0f;
  float seaAzimuth_ = 240.0f;
};

}  // namespace
}  // namespace archipelago::skerry

ARCHIPELAGO_ISLAND(skerry, "Skerry", Demo, archipelago::skerry::Skerry)
