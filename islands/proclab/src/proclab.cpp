// A demo of procedural generation: Earth-like land worked out from a seed, flown over under the
// real sky, with a new world on demand.

#include "land.hpp"

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/fly_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <future>
#include <memory>
#include <random>
#include <string>

namespace archipelago::proclab {
namespace {

using namespace input;

constexpr const char* kPanel = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; pointer-events: none; }
#panel { position: absolute; left: 16dp; top: 16dp; padding: 10dp 14dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-weight: bold; margin-bottom: 6dp; }
#world { font-size: 22dp; font-weight: bold; }
#time, #height { color: #c8d2dc; }
#state { color: #a9b6c4; margin-top: 4dp; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #8893a0; }
</style>
</head>
<body>
<div id="panel"><div id="title">Procedural Generation Lab</div><div id="world"></div><div id="time"></div><div id="height"></div><div id="state"></div></div>
<div id="hint"></div>
</body>
</rml>
)";

// An invented world has no real place, so the sun takes the path it would in the Alps' latitude.
constexpr kits::SkyClock::Place kPlace{.latitude = 47.0f, .longitude = 10.0f, .utcOffset = 2.0f, .north = {0.0f, 0.0f, -1.0f}};

constexpr char kKeyboardHint[] =
    "WASD to fly, Q E to sink and rise, Shift faster · Right mouse button or arrows to look · N for a new world · "
    "Time [ ], Space stops the clock · Esc to leave";
constexpr char kControllerHint[] =
    "Left stick to fly, triggers to sink and rise · Right stick to look · Y for a new world · LB and RB run the clock, "
    "A stops it · Back to leave";

class ProcLab final : public Island {
 public:
  void start(IslandContext& context) override {
    camera_.start(context, {});
    clock_.start(context, kPlace);
    Tuning& tuning = context.tuning();
    tuning.bind("world.seed", seed_);
    tuning.bind("scrub.hours_per_second", scrubSpeed_);

    Input& input = context.input();
    newWorld_ = input.addButton("new_world", {Key::N, ControllerButton::North});
    back_ = input.addButton("clock_back", {Key::LeftBracket, ControllerButton::LeftShoulder});
    forward_ = input.addButton("clock_forward", {Key::RightBracket, ControllerButton::RightShoulder});
    pause_ = input.addButton("clock_pause", {Key::Space, ControllerButton::South});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    context.debug().section("World");
    context.debug().button("New world", [this] { wantsNewWorld_ = true; });
    panel_ = &context.ui().load(kPanel);
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    // The first world is made before the first frame is drawn, from the seed the tuning gives, and
    // the camera set looking over it at its highest mountain.
    if (!patch_) {
      patch_ = Patch::generate(Terrain(static_cast<std::uint32_t>(seed_)));
      overlook();
    }
    if (input.pressed(newWorld_)) wantsNewWorld_ = true;
    if (!next_.valid()) {
      // A new world from a random seed, or from one typed into the tuning file.
      std::uint32_t seed = static_cast<std::uint32_t>(seed_);
      if (wantsNewWorld_) {
        wantsNewWorld_ = false;
        std::random_device random;
        seed = random() % 1000000u;
      }
      if (seed != patch_->seed()) next_ = std::async(std::launch::async, [seed] { return Patch::generate(Terrain(seed)); });
    }
    // A new world is made in the background and swapped in once it's ready; headless runs wait
    // for it, so what they show doesn't depend on the machine's speed.
    if (next_.valid() && (!context.realTime() || next_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
      patch_ = next_.get();
      seed_ = static_cast<float>(patch_->seed());
    }

    if (input.pressed(pause_)) clock_.setRunning(!clock_.running());
    clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);

    // Flying, never into the ground.
    glm::vec3 at = camera_.position();
    float ground = patch_->heightAt(at.x, at.z);
    camera_.update(context, at.y - ground);
    at = camera_.position();
    camera_.setPosition({at.x, std::max(at.y, patch_->heightAt(at.x, at.z) + kClearance), at.z});

    at = camera_.position();
    float hour = clock_.hour();
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("world", std::format("World {}", patch_->seed()));
    panel_->setText("time", std::format("{:02}:{:02}, {}", whole, minutes, clock_.running() ? "clock running" : "clock stopped"));
    panel_->setText("height", std::format("{:.0f} m above the sea, {:.0f} m above the ground", at.y, at.y - patch_->heightAt(at.x, at.z)));
    panel_->setText("state", next_.valid() ? "Making a new world..." : "");
    panel_->setText("hint", input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);
  }

  // Nothing here has edges to smooth but the land's against the sky.
  bool antiAliasing() const override { return false; }

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    camera_.place(scene.camera);
    scene.camera.nearPlane = 0.5f;
    scene.camera.farPlane = 2.0e7f;
    clock_.light(scene);
    scene.models.push_back({patch_->mesh(), glm::mat4(1.0f), glm::vec3(Patch::kBrightest), render::Surface::Plain, matte_});
  }

 private:
  // Sets the camera a few kilometers from the highest mountain, high over the land, facing it.
  void overlook() {
    glm::vec3 summit = patch_->summit();
    glm::vec2 away = glm::vec2(summit.x, summit.z);
    away = glm::length(away) > 1.0f ? -glm::normalize(away) : glm::vec2(0.0f, 1.0f);
    glm::vec2 spot = glm::vec2(summit.x, summit.z) + away * 7000.0f;
    glm::vec3 eye(spot.x, 0.0f, spot.y);
    eye.y = std::max(patch_->heightAt(eye.x, eye.z) + 600.0f, summit.y * 0.6f);
    camera_.setPosition(eye);
    camera_.face(summit - eye);
  }

  static constexpr float kClearance = 2.0f;  // meters the camera keeps above the ground

  kits::FlyCamera camera_;
  kits::SkyClock clock_;
  std::shared_ptr<const Patch> patch_;
  std::future<std::shared_ptr<const Patch>> next_;
  std::shared_ptr<const render::Material> matte_ = std::make_shared<render::Material>(render::Material{.roughness = 0.95f});
  ui::Document* panel_ = nullptr;
  bool wantsNewWorld_ = false;
  ButtonAction newWorld_{}, back_{}, forward_{}, pause_{}, quit_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  float seed_ = 1.0f;
  float scrubSpeed_ = 2.0f;
};

}  // namespace
}  // namespace archipelago::proclab

ARCHIPELAGO_ISLAND(proclab, "Procedural Generation Lab", Demo, archipelago::proclab::ProcLab)
