// A demo of water: the Gulf of Finland off Helsinki against five plain test shores along one coast,
// with nautical markers standing in it, under the real sky, the clock and the wind set by hand.

#include "coast.hpp"
#include "markers.hpp"

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/fly_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>

namespace archipelago::waterlab {
namespace {

using namespace input;

constexpr const char* kPanel = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; pointer-events: none; }
#side { position: absolute; left: 16dp; top: 16dp; width: 330dp; }
#panel { padding: 10dp 14dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-weight: bold; margin-bottom: 6dp; }
#time { font-size: 22dp; font-weight: bold; }
#date, #place { color: #c8d2dc; }
#wind { margin-top: 6dp; }
#from, #shore { color: #c8d2dc; }
#state { color: #a9b6c4; margin-top: 4dp; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #8893a0; }
#controls { margin-top: 8dp; padding: 8dp 14dp 2dp; background-color: #10151cc0; pointer-events: auto; }
.label { font-size: 11dp; color: #a9b6c4; }
input.range { display: block; width: 100%; height: 22dp; }
input.range slidertrack { height: 4dp; margin-top: 9dp; background-color: #e8eef540; }
input.range sliderbar { width: 16dp; height: 16dp; margin-top: 3dp; border-radius: 8dp; background-color: #e8eef5; }
input.range sliderbar:hover, input.range sliderbar:active { background-color: #ffe29a; }
input.range sliderarrowdec, input.range sliderarrowinc { width: 0dp; height: 0dp; }
.scale { display: flex; flex-direction: row; justify-content: space-between; font-size: 10dp; color: #8893a0; margin-bottom: 6dp; }
</style>
</head>
<body>
<div id="side">
<div id="panel"><div id="title">Water Lab</div><div id="time"></div><div id="date"></div><div id="place"></div>
<div id="wind"></div><div id="from"></div><div id="shore"></div><div id="state"></div></div>
<div id="controls">
<div class="label">Time</div>
<input type="range" id="clock" min="0" max="24" step="0.01" value="0"/>
<div class="scale"><span>00</span><span>06</span><span>12</span><span>18</span><span>24</span></div>
<div class="label">Wind, meters a second</div>
<input type="range" id="windspeed" min="0" max="32" step="0.1" value="5"/>
<div class="scale"><span>0</span><span>8</span><span>16</span><span>24</span><span>32</span></div>
<div class="label">Wind from</div>
<input type="range" id="windfrom" min="0" max="360" step="1" value="255"/>
<div class="scale"><span>N</span><span>E</span><span>S</span><span>W</span><span>N</span></div>
</div>
</div>
<div id="hint"></div>
</body>
</rml>
)";

constexpr const char* kPlaceName = "off Helsinki";

constexpr char kKeyboardHint[] =
    "WASD to fly, Q E to sink and rise, Shift faster · Right mouse button or arrows to look · 1 to 5 for each shore · "
    "Time [ ], wind - =, wind's way , . · Space stops the clock · Esc to leave";
constexpr char kControllerHint[] =
    "Left stick to fly, triggers to sink and rise · Right stick to look · D-pad left and right for each shore, up and down "
    "for the wind · X and Y turn the wind · LB and RB run the clock, A stops it · Back to leave";

// A compass direction's name, such as "WSW", from its azimuth in degrees.
const char* compassName(float azimuth) {
  static constexpr const char* kPoints[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                            "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
  int point = static_cast<int>(std::floor(std::fmod(azimuth + 360.0f + 11.25f, 360.0f) / 22.5f)) % 16;
  return kPoints[point];
}

// The wind's name on the Beaufort scale, by its speed in meters a second.
const char* windName(float speed) {
  struct Step {
    float below;
    const char* name;
  };
  static constexpr Step kScale[] = {{0.5f, "calm"},          {1.6f, "light air"},    {3.4f, "light breeze"},
                                    {5.5f, "gentle breeze"}, {8.0f, "moderate breeze"}, {10.8f, "fresh breeze"},
                                    {13.9f, "strong breeze"}, {17.2f, "near gale"},   {20.8f, "gale"},
                                    {24.5f, "strong gale"},  {28.5f, "storm"},       {32.7f, "violent storm"}};
  for (const Step& step : kScale) {
    if (speed < step.below) return step.name;
  }
  return "hurricane force";
}

class WaterLab final : public Island {
 public:
  void start(IslandContext& context) override {
    camera_.start(context, {});
    Tuning& tuning = context.tuning();
    tuning.bind("place.sea_azimuth", seaAzimuth_);
    tuning.bind("scrub.hours_per_second", scrubSpeed_);
    tuning.bind("water.absorption", absorption_);
    tuning.bind("water.scattering", scattering_);
    tuning.bind("water.wind_speed", windSpeed_);
    tuning.bind("water.wind_from", windFrom_);
    tuning.bind("water.wind_change", windChange_);
    tuning.bind("water.wind_turn", windTurn_);
    tuning.bind("ground.color", groundColor_);
    // The coast faces the open sea at its azimuth, so north is that far round from the sea's way.
    float turn = glm::radians(seaAzimuth_ - 180.0f);
    north_ = glm::vec3(std::sin(turn), 0.0f, std::cos(turn));
    clock_.start(context, {.north = north_});
    view(0);

    Input& input = context.input();
    back_ = input.addButton("clock_back", {Key::LeftBracket, ControllerButton::LeftShoulder});
    forward_ = input.addButton("clock_forward", {Key::RightBracket, ControllerButton::RightShoulder});
    pause_ = input.addButton("clock_pause", {Key::Space, ControllerButton::South});
    calmer_ = input.addButton("wind_down", {Key::Minus, ControllerButton::DpadDown});
    windier_ = input.addButton("wind_up", {Key::Equals, ControllerButton::DpadUp});
    windLeft_ = input.addButton("wind_turn_left", {Key::Comma, ControllerButton::West});
    windRight_ = input.addButton("wind_turn_right", {Key::Period, ControllerButton::North});
    previous_ = input.addButton("shore_previous", {ControllerButton::DpadLeft});
    next_ = input.addButton("shore_next", {ControllerButton::DpadRight});
    constexpr Key kDigits[] = {Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5};
    for (std::size_t i = 0; i < shoreKeys_.size(); ++i) {
      shoreKeys_[i] = input.addButton(std::format("shore_{}", i + 1), {kDigits[i]});
    }
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    panel_ = &context.ui().load(kPanel);
    markers_ = makeMarkers();
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    if (input.pressed(pause_)) clock_.setRunning(!clock_.running());
    for (std::size_t i = 0; i < shoreKeys_.size(); ++i) {
      if (input.pressed(shoreKeys_[i])) view(i);
    }
    if (input.pressed(previous_)) view((shore_ + Coast::kShores.size() - 1) % Coast::kShores.size());
    if (input.pressed(next_)) view((shore_ + 1) % Coast::kShores.size());
    // Flying, never below the ground or the water.
    glm::vec3 at = camera_.position();
    float below = std::max(coast_.height(at.x, at.z), 0.0f);
    camera_.update(context, at.y - below);
    at = camera_.position();
    camera_.setPosition({at.x, std::max(at.y, std::max(coast_.height(at.x, at.z), 0.0f) + kClearance), at.z});
    clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);
    if (input.held(windier_)) windSpeed_ += seconds * windChange_;
    if (input.held(calmer_)) windSpeed_ -= seconds * windChange_;
    if (input.held(windRight_)) windFrom_ += seconds * windTurn_;
    if (input.held(windLeft_)) windFrom_ -= seconds * windTurn_;
    for (const std::string& id : panel_->takeChanges()) {
      if (id == "clock") clock_.setHour(panel_->value("clock"));
      if (id == "windspeed") windSpeed_ = panel_->value("windspeed");
      if (id == "windfrom") windFrom_ = panel_->value("windfrom");
    }
    windSpeed_ = std::clamp(windSpeed_, 0.0f, 32.0f);
    windFrom_ = std::fmod(windFrom_ + 360.0f, 360.0f);
    // The waves move on whether the clock runs or not.
    waterTime_ += seconds;

    float hour = clock_.hour();
    panel_->setValue("clock", std::round(hour * 100.0f) / 100.0f);
    panel_->setValue("windspeed", std::round(windSpeed_ * 10.0f) / 10.0f);
    panel_->setValue("windfrom", std::round(windFrom_));
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("time", std::format("{:02}:{:02}", whole, minutes));
    panel_->setText("date", dateLine());
    panel_->setText("place", placeLine());
    panel_->setText("wind", std::format("Wind {:.1f} m/s, {}", windSpeed_, windName(windSpeed_)));
    panel_->setText("from", std::format("from {} ({:.0f}°)", compassName(windFrom_), windFrom_));
    panel_->setText("shore", std::format("Shore {}: {}", shore_ + 1, Coast::kShores[shore_].name));
    panel_->setText("state", clock_.running() ? std::format("clock running, a day in {:.0f} minutes", clock_.dayMinutes()) : "clock stopped");
    panel_->setText("hint", input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);
  }

  // Flies the camera to look at a shore from over the water, off to one side, so its slope and its
  // waterline both show.
  void view(std::size_t shore) {
    shore_ = shore;
    float x = Coast::kShores[shore].x;
    glm::vec3 eye(x + 16.0f, 3.0f, -18.0f);
    camera_.setPosition(eye);
    camera_.face(glm::vec3(x, 0.3f, -1.0f) - eye);
  }

  // The way a compass direction points across the world, from its azimuth in degrees.
  glm::vec3 compass(float azimuth) const {
    glm::vec3 east = glm::cross(north_, glm::vec3(0.0f, 1.0f, 0.0f));
    float a = glm::radians(azimuth);
    return north_ * std::cos(a) + east * std::sin(a);
  }

  // The date and the clock's time zone, such as "25 August 2026, UTC+3".
  std::string dateLine() const {
    static constexpr const char* kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                                              "July",    "August",   "September", "October", "November", "December"};
    int month = std::clamp(clock_.month(), 1, 12);
    return std::format("{} {} {}, UTC{:+g}", clock_.day(), kMonths[month - 1], clock_.year(), clock_.place().utcOffset);
  }

  // Where the water is, such as "60.15° N, 24.95° E, off Helsinki".
  std::string placeLine() const {
    const kits::SkyClock::Place& place = clock_.place();
    return std::format("{:.2f}° {}, {:.2f}° {}, {}", std::abs(place.latitude), place.latitude >= 0.0f ? 'N' : 'S',
                       std::abs(place.longitude), place.longitude >= 0.0f ? 'E' : 'W', kPlaceName);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    camera_.place(scene.camera);
    scene.camera.nearPlane = 0.1f;
    scene.camera.farPlane = 2.0e7f;  // past the edges of the water and the land

    clock_.light(scene);
    scene.shadows = true;
    scene.shadowDistance = 80.0f;

    scene.models.push_back({coast_.land(), glm::mat4(1.0f), groundColor_});
    scene.models.push_back({coast_.boulders(), glm::mat4(1.0f), groundColor_});
    scene.models.push_back({markers_.mesh, glm::mat4(1.0f), glm::vec3(1.0f)});
    scene.boxes.insert(scene.boxes.end(), markers_.boxes.begin(), markers_.boxes.end());

    // The wind blows from its compass direction, so toward the opposite one.
    glm::vec3 toward = -compass(windFrom_);
    render::Water water;
    water.time = waterTime_;
    water.wind = glm::vec2(toward.x, toward.z) * windSpeed_;
    water.absorption = absorption_;
    water.scattering = scattering_;
    water.ground = coast_.heights();
    scene.water = water;
  }

 private:
  static constexpr float kClearance = 0.5f;  // meters the camera keeps above the ground and water

  Coast coast_;
  Markers markers_;
  kits::FlyCamera camera_;
  kits::SkyClock clock_;
  ui::Document* panel_ = nullptr;
  std::size_t shore_ = 0;
  std::array<ButtonAction, Coast::kShores.size()> shoreKeys_{};
  ButtonAction back_{}, forward_{}, pause_{}, calmer_{}, windier_{}, windLeft_{}, windRight_{}, previous_{}, next_{}, quit_{};
  float waterTime_ = 0.0f;
  glm::vec3 north_{0.0f, 0.0f, -1.0f};

  // Tuning: defaults, until tuning.toml says otherwise.
  float seaAzimuth_ = 240.0f;
  float scrubSpeed_ = 2.0f;
  glm::vec3 absorption_{0.5f, 0.18f, 0.22f};
  glm::vec3 scattering_{0.008f, 0.012f, 0.014f};
  float windSpeed_ = 5.0f;
  float windFrom_ = 255.0f;
  float windChange_ = 4.0f;
  float windTurn_ = 45.0f;
  glm::vec3 groundColor_{0.18f};
};

}  // namespace
}  // namespace archipelago::waterlab

ARCHIPELAGO_ISLAND(waterlab, "Water Lab", Demo, archipelago::waterlab::WaterLab)
