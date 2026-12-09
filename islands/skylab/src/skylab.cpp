// A tool for the sky alone: a plain grey floor under the open sky, through a day and night off
// Helsinki, seen standing on the floor and looking around, with the clock set by hand.

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/look_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>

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
#date, #place { color: #c8d2dc; }
#state { color: #a9b6c4; margin-top: 4dp; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #8893a0; }
#timeline { position: absolute; left: 15%; right: 15%; bottom: 46dp; padding: 8dp 14dp 6dp; background-color: #10151cc0; pointer-events: auto; }
input.range { display: block; width: 100%; height: 22dp; }
input.range slidertrack { height: 4dp; margin-top: 9dp; background-color: #e8eef540; }
input.range sliderbar { width: 16dp; height: 16dp; margin-top: 3dp; border-radius: 8dp; background-color: #e8eef5; }
input.range sliderbar:hover, input.range sliderbar:active { background-color: #ffe29a; }
input.range sliderarrowdec, input.range sliderarrowinc { width: 0dp; height: 0dp; }
#hours { display: flex; flex-direction: row; justify-content: space-between; font-size: 11dp; color: #8893a0; }
</style>
</head>
<body>
<div id="panel"><div id="title">Sky Lab</div><div id="time"></div><div id="date"></div><div id="place"></div><div id="state"></div></div>
<div id="timeline">
<input type="range" id="clock" min="0" max="24" step="0.01" value="0"/>
<div id="hours"><span>00</span><span>03</span><span>06</span><span>09</span><span>12</span><span>15</span><span>18</span><span>21</span><span>24</span></div>
</div>
<div id="hint"></div>
</body>
</rml>
)";

// Skerry's place: the archipelago off Helsinki, on Finnish summer time; north is along -z.
constexpr kits::SkyClock::Place kPlace{.latitude = 60.15f, .longitude = 24.95f, .utcOffset = 3.0f, .north = {0.0f, 0.0f, -1.0f}};
constexpr const char* kPlaceName = "off Helsinki";

constexpr char kKeyboardHint[] =
    "Drag the time or hold [ and ] · Space to stop or start it · Right mouse button or WASD to look around · Esc to leave";
constexpr char kControllerHint[] =
    "LB and RB to run the clock back and forward · A to stop or start it · Either stick to look around · Back to leave";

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
    // Standing on the floor and turning in place, as a person looks around at the sky.
    camera_.start(context, {.yaw = 3.14159f, .pitch = 0.12f, .minPitch = -0.8f, .maxPitch = 1.5f, .turnWithMoveKeys = true});
    clock_.start(context, kPlace);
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
    if (input.pressed(pause_)) clock_.setRunning(!clock_.running());
    camera_.update(context);
    clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);
    for (const std::string& id : panel_->takeChanges()) {
      if (id == "clock") clock_.setHour(panel_->value("clock"));
    }
    float hour = clock_.hour();
    panel_->setValue("clock", std::round(hour * 100.0f) / 100.0f);
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("time", std::format("{:02}:{:02}", whole, minutes));
    panel_->setText("date", dateLine());
    panel_->setText("place", placeLine());
    panel_->setText("state", clock_.running() ? std::format("running, a day in {:.0f} minutes", clock_.dayMinutes()) : "stopped");
    panel_->setText("hint", input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);
  }

  // The date and the clock's time zone, such as "25 August 2026, UTC+3".
  std::string dateLine() const {
    static constexpr const char* kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                                              "July",    "August",   "September", "October", "November", "December"};
    int month = std::clamp(clock_.month(), 1, 12);
    return std::format("{} {} {}, UTC{:+g}", clock_.day(), kMonths[month - 1], clock_.year(), clock_.place().utcOffset);
  }

  // Where the sky is seen from, such as "60.15° N, 24.95° E, off Helsinki".
  std::string placeLine() const {
    const kits::SkyClock::Place& place = clock_.place();
    return std::format("{:.2f}° {}, {:.2f}° {}, {}", std::abs(place.latitude), place.latitude >= 0.0f ? 'N' : 'S',
                       std::abs(place.longitude), place.longitude >= 0.0f ? 'E' : 'W', kPlaceName);
  }

  // Nothing here has edges to smooth but the floor's, at the horizon.
  bool antiAliasing() const override { return false; }

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    camera_.place(scene.camera, glm::vec3(0.0f, 1.6f, 0.0f));
    scene.camera.farPlane = 8000.0f;
    clock_.light(scene);
    scene.shadows = true;
    scene.models.push_back({floor_, glm::mat4(1.0f), floorColor_});
  }

 private:
  kits::LookCamera camera_;
  kits::SkyClock clock_;
  std::shared_ptr<const render::Mesh> floor_;
  ui::Document* panel_ = nullptr;
  ButtonAction back_{}, forward_{}, pause_{}, quit_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  float scrubSpeed_ = 2.0f;
  glm::vec3 floorColor_{0.18f};
};

}  // namespace
}  // namespace archipelago::skylab

ARCHIPELAGO_ISLAND(skylab, "Sky Lab", Demo, archipelago::skylab::SkyLab)
