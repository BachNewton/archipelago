// A demo of water: a shore in the archipelago off Helsinki, granite and a sandy cove, with the
// camera circling a point near the waterline.

#include "shore.hpp"

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/orbit_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

namespace archipelago::skerry {
namespace {

using namespace input;

// Where the camera circles: the cove's waterline.
constexpr glm::vec3 kTarget{-6.0f, 0.6f, 4.0f};
// Never closer to the ground under it than this, in meters.
constexpr float kCameraClearance = 0.4f;

std::shared_ptr<const render::Mesh> square(float size) {
  auto mesh = std::make_shared<render::Mesh>();
  float h = size * 0.5f;
  glm::vec3 up(0.0f, 1.0f, 0.0f);
  mesh->vertices = {{{-h, 0.0f, -h}, up}, {{-h, 0.0f, h}, up}, {{h, 0.0f, h}, up}, {{h, 0.0f, -h}, up}};
  mesh->indices = {0, 1, 2, 0, 2, 3};
  return mesh;
}

class Skerry final : public Island {
 public:
  void start(IslandContext& context) override {
    camera_.start(context, {.yaw = -0.3f, .pitch = 0.16f, .distance = 12.0f, .minPitch = -0.1f, .maxPitch = 1.4f,
                            .minDistance = 3.0f, .maxDistance = 90.0f});
    Tuning& tuning = context.tuning();
    tuning.bind("granite.color", graniteColor_);
    tuning.bind("sand.color", sandColor_);
    tuning.bind("water.color", waterColor_);
    tuning.bind("place.sea_azimuth", seaAzimuth_);
    // The shore faces the open sea at its azimuth, so north is that far round from the sea's way.
    float turn = glm::radians(seaAzimuth_ - 180.0f);
    clock_.start(context, {.north = glm::vec3(std::sin(turn), 0.0f, std::cos(turn))});
    quit_ = context.input().addButton("quit", {Key::Escape, ControllerButton::Back});

    water_ = square(8000.0f);
  }

  void update(IslandContext& context, float seconds) override {
    if (context.input().pressed(quit_)) {
      context.quit();
      return;
    }
    camera_.update(context);
    clock_.update(seconds);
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

    scene.models.push_back({shore_.rock(), glm::mat4(1.0f), graniteColor_, render::Surface::Rock});
    scene.models.push_back({shore_.sand(), glm::mat4(1.0f), sandColor_});
    for (const auto& island : shore_.islands()) scene.models.push_back({island, glm::mat4(1.0f), graniteColor_, render::Surface::Rock});
    scene.models.push_back({water_, glm::mat4(1.0f), waterColor_});
  }

 private:
  Shore shore_;
  kits::OrbitCamera camera_;
  kits::SkyClock clock_;
  std::shared_ptr<const render::Mesh> water_;
  ButtonAction quit_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  glm::vec3 graniteColor_{0.42f, 0.33f, 0.30f};
  glm::vec3 sandColor_{0.55f, 0.47f, 0.36f};
  glm::vec3 waterColor_{0.02f, 0.05f, 0.06f};
  float seaAzimuth_ = 240.0f;
};

}  // namespace
}  // namespace archipelago::skerry

ARCHIPELAGO_ISLAND(skerry, "Skerry", Demo, archipelago::skerry::Skerry)
