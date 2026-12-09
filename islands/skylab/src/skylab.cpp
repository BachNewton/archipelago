// A tool for the sky alone: a plain grey floor under the open sky, through a day and night off
// Helsinki, the camera circling a point on the floor and the clock run forward or back by hand.

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/orbit_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <cmath>
#include <format>
#include <memory>

namespace archipelago::skylab {
namespace {

using namespace input;

constexpr const char* kPanel = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; pointer-events: none; }
#panel { position: absolute; left: 16dp; top: 16dp; padding: 10dp 14dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-weight: bold; margin-bottom: 6dp; }
#time { font-size: 22dp; font-weight: bold; }
#state { color: #a9b6c4; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #8893a0; }
</style>
</head>
<body>
<div id="panel"><div id="title">Sky Lab</div><div id="time"></div><div id="state"></div></div>
<div id="hint"></div>
</body>
</rml>
)";

constexpr char kKeyboardHint[] =
    "[ and ] to run the clock back and forward · Space to stop or start it · Hold the right mouse button or use WASD to turn · "
    "Wheel to zoom · Esc to leave";
constexpr char kControllerHint[] =
    "LB and RB to run the clock back and forward · A to stop or start it · Right stick to turn · Triggers to zoom · Back to leave";

std::shared_ptr<const render::Mesh> square(float size) {
  auto mesh = std::make_shared<render::Mesh>();
  float h = size * 0.5f;
  glm::vec3 up(0.0f, 1.0f, 0.0f);
  mesh->vertices = {{{-h, 0.0f, -h}, up}, {{-h, 0.0f, h}, up}, {{h, 0.0f, h}, up}, {{h, 0.0f, -h}, up}};
  mesh->indices = {0, 1, 2, 0, 2, 3};
  return mesh;
}

class SkyLab final : public Island {
 public:
  void start(IslandContext& context) override {
    camera_.start(context, {.yaw = 0.0f, .pitch = 0.08f, .distance = 6.0f, .minPitch = -0.6f, .maxPitch = 1.45f,
                            .minDistance = 2.0f, .maxDistance = 60.0f});
    clock_.start(context, {.north = glm::vec3(0.0f, 0.0f, -1.0f)});
    Tuning& tuning = context.tuning();
    tuning.bind("scrub.hours_per_second", scrubSpeed_);
    tuning.bind("floor.color", floorColor_);
    Input& input = context.input();
    back_ = input.addButton("clock_back", {Key::LeftBracket, ControllerButton::LeftShoulder});
    forward_ = input.addButton("clock_forward", {Key::RightBracket, ControllerButton::RightShoulder});
    pause_ = input.addButton("clock_pause", {Key::Space, ControllerButton::South});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    panel_ = &context.ui().load(kPanel);
    floor_ = square(20000.0f);
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    if (input.pressed(pause_)) paused_ = !paused_;
    camera_.update(context);
    if (!paused_) clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);
    float hour = clock_.hour();
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("time", std::format("{:02}:{:02}", whole, minutes));
    panel_->setText("state", paused_ ? "stopped" : "running, a day in 20 minutes");
    panel_->setText("hint", input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    camera_.place(scene.camera, glm::vec3(0.0f, 1.6f, 0.0f));
    scene.camera.farPlane = 8000.0f;
    clock_.light(scene);
    scene.shadows = true;
    scene.models.push_back({floor_, glm::mat4(1.0f), floorColor_});
  }

 private:
  kits::OrbitCamera camera_;
  kits::SkyClock clock_;
  std::shared_ptr<const render::Mesh> floor_;
  ui::Document* panel_ = nullptr;
  ButtonAction back_{}, forward_{}, pause_{}, quit_{};
  bool paused_ = false;

  // Tuning: defaults, until tuning.toml says otherwise.
  float scrubSpeed_ = 2.0f;
  glm::vec3 floorColor_{0.18f};
};

}  // namespace
}  // namespace archipelago::skylab

ARCHIPELAGO_ISLAND(skylab, "Sky Lab", Tool, archipelago::skylab::SkyLab)
