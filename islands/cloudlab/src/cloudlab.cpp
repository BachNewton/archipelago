// A demo of clouds alone: cumulus over a plain grey floor and three plain grey peaks, under the
// real sky off Helsinki, flown through freely, with the clock and the cloud cover set by hand.

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/fly_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <memory>
#include <numbers>
#include <string>

namespace archipelago::cloudlab {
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
#date, #place, #where { color: #c8d2dc; }
#cover { margin-top: 6dp; }
#noise { color: #c8d2dc; }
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
<div id="panel"><div id="title">Cloud Lab</div><div id="time"></div><div id="date"></div><div id="place"></div>
<div id="cover"></div><div id="noise"></div><div id="where"></div><div id="state"></div></div>
<div id="controls">
<div class="label">Time</div>
<input type="range" id="clock" min="0" max="24" step="0.01" value="0"/>
<div class="scale"><span>00</span><span>06</span><span>12</span><span>18</span><span>24</span></div>
<div class="label">Cloud cover</div>
<input type="range" id="coverage" min="0" max="1" step="0.01" value="0.45"/>
<div class="scale"><span>clear</span><span>scattered</span><span>broken</span><span>overcast</span></div>
</div>
</div>
<div id="hint"></div>
</body>
</rml>
)";

// Skerry's place, as the other labs': the archipelago off Helsinki, on Finnish summer time; north is along -z.
constexpr kits::SkyClock::Place kPlace{.latitude = 60.15f, .longitude = 24.95f, .utcOffset = 3.0f, .north = {0.0f, 0.0f, -1.0f}};
constexpr const char* kPlaceName = "off Helsinki";

constexpr char kKeyboardHint[] =
    "WASD to fly, Q E to sink and rise, Shift faster · Right mouse button or arrows to look · 1 to 5 for each view · "
    "Time [ ], cloud cover - =, noise N · Space stops the clock · Esc to leave";
constexpr char kControllerHint[] =
    "Left stick to fly, triggers to sink and rise · Right stick to look · D-pad left and right for each view, up and down "
    "for the cloud cover · Y for the next noise · LB and RB run the clock, A stops it · Back to leave";

// The floor, to the horizon, as Sky Lab's: rings around the middle, each 15% wider than the one
// inside it, out to 10,000 km, where the air has hidden it in the sky's own glow.
std::shared_ptr<const render::Mesh> floorToHorizon() {
  constexpr std::uint32_t kAround = 96;
  constexpr float kFirst = 0.5f, kGrowth = 1.15f, kFarthest = 1.0e7f;
  auto mesh = std::make_shared<render::Mesh>();
  glm::vec3 up(0.0f, 1.0f, 0.0f);
  mesh->vertices.push_back({{0.0f, 0.0f, 0.0f}, up});
  std::uint32_t rings = 0;
  for (float radius = kFirst; radius < kFarthest * kGrowth; radius *= kGrowth, ++rings) {
    for (std::uint32_t i = 0; i < kAround; ++i) {
      float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kAround;
      mesh->vertices.push_back({{radius * std::cos(angle), 0.0f, radius * std::sin(angle)}, up});
    }
  }
  for (std::uint32_t i = 0; i < kAround; ++i) {
    std::uint32_t next = (i + 1) % kAround;
    mesh->indices.insert(mesh->indices.end(), {0, 1 + next, 1 + i});
  }
  for (std::uint32_t ring = 0; ring + 1 < rings; ++ring) {
    std::uint32_t inner = 1 + ring * kAround, outer = inner + kAround;
    for (std::uint32_t i = 0; i < kAround; ++i) {
      std::uint32_t next = (i + 1) % kAround;
      mesh->indices.insert(mesh->indices.end(), {inner + i, inner + next, outer + next, inner + i, outer + next, outer + i});
    }
  }
  return mesh;
}

// A plain peak: a cone a kilometer high and a kilometer out from its middle at the foot, its
// sides steepening toward the top, sized and placed by its model's transform.
constexpr float kPeakSteepening = 1.6f;

// How high a peak one unit high and one unit out stands at a distance from its middle.
float peakHeightAt(float out) { return out >= 1.0f ? 0.0f : 1.0f - std::pow(out, 1.0f / kPeakSteepening); }

std::shared_ptr<const render::Mesh> peakMesh() {
  constexpr std::uint32_t kAround = 96, kRings = 48;
  auto mesh = std::make_shared<render::Mesh>();
  for (std::uint32_t ring = 0; ring <= kRings; ++ring) {
    float up = static_cast<float>(ring) / kRings;
    float out = std::pow(1.0f - up, kPeakSteepening);
    // The slope's steepness here: how far out the side moves for each unit up.
    float lean = kPeakSteepening * std::pow(std::max(1.0f - up, 1e-3f), kPeakSteepening - 1.0f);
    for (std::uint32_t i = 0; i < kAround; ++i) {
      float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kAround;
      glm::vec3 around(std::cos(angle), 0.0f, std::sin(angle));
      mesh->vertices.push_back({around * out + glm::vec3(0.0f, up, 0.0f), glm::normalize(around + glm::vec3(0.0f, lean, 0.0f))});
    }
  }
  for (std::uint32_t ring = 0; ring < kRings; ++ring) {
    std::uint32_t lower = ring * kAround, upper = lower + kAround;
    for (std::uint32_t i = 0; i < kAround; ++i) {
      std::uint32_t next = (i + 1) % kAround;
      mesh->indices.insert(mesh->indices.end(), {lower + i, upper + next, lower + next, lower + i, upper + i, upper + next});
    }
  }
  return mesh;
}

struct Peak {
  glm::vec2 at;  // x and z
  float height;
  float reach;   // meters out from its middle at the foot
};
// One that stops short of the clouds' bases, one that ends among the clouds, and one that stands
// through them, in a row across the opening view and further off the taller they are.
constexpr std::array<Peak, 3> kPeaks{{{{-9000.0f, -15000.0f}, 900.0f, 1700.0f},
                                      {{1500.0f, -24000.0f}, 1900.0f, 3400.0f},
                                      {{15000.0f, -34000.0f}, 4800.0f, 7000.0f}}};

struct View {
  const char* name;
};
// The noises a cloud's lumps can be made from, while the owner chooses one.
constexpr std::array<const char*, 3> kNoises{"round billows of mixed sizes", "smooth noise",
                                             "smooth noise swollen by billows (the usual recipe's)"};

constexpr std::array<View, 5> kViews{{{"from the ground"},
                                      {"from a summit above the clouds"},
                                      {"among the clouds"},
                                      {"from high above"},
                                      {"from the ground, toward the sun"}}};

class CloudLab final : public Island {
 public:
  void start(IslandContext& context) override {
    camera_.start(context, {});
    clock_.start(context, kPlace);
    Tuning& tuning = context.tuning();
    tuning.bind("scrub.hours_per_second", scrubSpeed_);
    tuning.bind("floor.color", floorColor_);
    tuning.bind("clouds.coverage", clouds_.coverage);
    tuning.bind("clouds.base", clouds_.base);
    tuning.bind("clouds.thickness", clouds_.thickness);
    tuning.bind("clouds.density", clouds_.density);
    tuning.bind("clouds.wind_speed", windSpeed_);
    tuning.bind("clouds.wind_from", windFrom_);
    tuning.bind("clouds.cover_change", coverChange_);
    tuning.bind("quality.scale", clouds_.quality.scale);
    tuning.bind("quality.steps", steps_);
    tuning.bind("quality.sun_steps", sunSteps_);
    tuning.bind("clouds.metered", clouds_.metered);
    tuning.bind("clouds.sunbeams", clouds_.sunbeams);
    tuning.bind("clouds.haze", clouds_.haze);
    tuning.bind("clouds.shadows", clouds_.shadows);
    tuning.bind("clouds.noise", noise_);
    // The debug menu's lines, and the opening view, as tuning too, so a headless run can set them
    // with --tune.
    tuning.bind("debug.clouds", showClouds_);
    tuning.bind("debug.peaks", showPeaks_);
    tuning.bind("debug.panel", showPanel_);
    tuning.bind("start.view", startView_);
    DebugOptions& debug = context.debug();
    debug.section("Clouds");
    debug.toggle("Clouds", showClouds_);
    debug.toggle("Peaks", showPeaks_);
    debug.toggle("Panel and hints", showPanel_);
    debug.choice("Lumps' noise", noise_, {"Round billows, mixed sizes", "Smooth noise", "Smooth swollen by billows"});
    debug.slider("Bases' height, m", clouds_.base, 300.0f, 4000.0f, 100.0f);
    debug.slider("Bases to highest tops, m", clouds_.thickness, 500.0f, 6000.0f, 100.0f);
    debug.slider("Density, times", clouds_.density, 0.1f, 3.0f, 0.1f);
    debug.slider("Wind, m/s", windSpeed_, 0.0f, 40.0f, 1.0f);
    debug.toggle("Shadows on the ground", clouds_.shadows);
    debug.toggle("Sunbeams", clouds_.sunbeams);
    debug.slider("Damp air under them, times the air's haze", clouds_.haze, 0.0f, 20.0f, 1.0f);
    debug.section("Clouds' cost");
    debug.slider("Picture size against the scene's", clouds_.quality.scale, 0.25f, 1.0f, 0.125f);
    debug.slider("Steps along a sight line", steps_, 16.0f, 256.0f, 16.0f);
    debug.slider("Steps toward the sun", sunSteps_, 1.0f, 12.0f, 1.0f);

    Input& input = context.input();
    back_ = input.addButton("clock_back", {Key::LeftBracket, ControllerButton::LeftShoulder});
    forward_ = input.addButton("clock_forward", {Key::RightBracket, ControllerButton::RightShoulder});
    pause_ = input.addButton("clock_pause", {Key::Space, ControllerButton::South});
    clearer_ = input.addButton("cover_down", {Key::Minus, ControllerButton::DpadDown});
    cloudier_ = input.addButton("cover_up", {Key::Equals, ControllerButton::DpadUp});
    nextNoise_ = input.addButton("noise_next", {Key::N, ControllerButton::North});
    previous_ = input.addButton("view_previous", {ControllerButton::DpadLeft});
    next_ = input.addButton("view_next", {ControllerButton::DpadRight});
    constexpr Key kDigits[] = {Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5};
    for (std::size_t i = 0; i < viewKeys_.size(); ++i) viewKeys_[i] = input.addButton(std::format("view_{}", i + 1), {kDigits[i]});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    panel_ = &context.ui().load(kPanel);
    floor_ = floorToHorizon();
    peak_ = peakMesh();
    // Fully matte, as the other labs' test shapes: nothing here is an attempt at rock.
    auto matte = std::make_shared<render::Material>();
    matte->roughness = 1.0f;
    matte_ = matte;
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    // The opening view comes from the tuning, which is read after start().
    if (!opened_) {
      opened_ = true;
      view(static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(startView_)), 1, static_cast<int>(kViews.size())) - 1));
    }
    if (input.pressed(pause_)) clock_.setRunning(!clock_.running());
    if (input.pressed(nextNoise_)) noise_ = static_cast<float>((noiseIndex() + 1) % kNoises.size());
    for (std::size_t i = 0; i < viewKeys_.size(); ++i) {
      if (input.pressed(viewKeys_[i])) view(i);
    }
    if (input.pressed(previous_)) view((view_ + kViews.size() - 1) % kViews.size());
    if (input.pressed(next_)) view((view_ + 1) % kViews.size());

    // Flying, never below the floor or inside a peak.
    glm::vec3 at = camera_.position();
    camera_.update(context, at.y - ground(at));
    at = camera_.position();
    camera_.setPosition({at.x, std::max(at.y, ground(at) + kEyeHeight), at.z});

    clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);
    if (input.held(cloudier_)) clouds_.coverage += seconds * coverChange_;
    if (input.held(clearer_)) clouds_.coverage -= seconds * coverChange_;
    for (const std::string& id : panel_->takeChanges()) {
      if (id == "clock") clock_.setHour(panel_->value("clock"));
      if (id == "coverage") clouds_.coverage = panel_->value("coverage");
    }
    clouds_.coverage = std::clamp(clouds_.coverage, 0.0f, 1.0f);
    // The clouds drift with the wind whether the clock runs or not. It blows from its compass
    // direction, so toward the opposite one.
    glm::vec3 toward = -compass(windFrom_);
    clouds_.drift += glm::vec2(toward.x, toward.z) * windSpeed_ * seconds;

    float hour = clock_.hour();
    panel_->setValue("clock", std::round(hour * 100.0f) / 100.0f);
    panel_->setValue("coverage", std::round(clouds_.coverage * 100.0f) / 100.0f);
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("time", std::format("{:02}:{:02}", whole, minutes));
    panel_->setText("date", dateLine());
    panel_->setText("place", placeLine());
    panel_->setText("cover", std::format("Cloud cover {:.0f}%, bases at {:.0f} m, tops to {:.0f} m", clouds_.coverage * 100.0f, clouds_.base,
                                         clouds_.base + clouds_.thickness));
    panel_->setText("noise", std::format("Noise {} of {}: {}", noiseIndex() + 1, kNoises.size(), kNoises[noiseIndex()]));
    panel_->setText("where", std::format("View {}: {} · {:.0f} m up", view_ + 1, kViews[view_].name, camera_.position().y));
    panel_->setText("state", clock_.running() ? std::format("clock running, a day in {:.0f} minutes", clock_.dayMinutes()) : "clock stopped");
    panel_->setStyle("side", "display", showPanel_ ? "block" : "none");
    panel_->setText("hint", !showPanel_ ? "" : input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);
  }

  // Which noise the clouds' lumps are made from, as the debug menu's choice holds it.
  std::size_t noiseIndex() const {
    return static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(noise_)), 0, static_cast<int>(kNoises.size()) - 1));
  }

  // The ground's height under a point: the floor, or a peak standing on it.
  float ground(glm::vec3 at) const {
    float height = 0.0f;
    if (!showPeaks_) return height;
    for (const Peak& peak : kPeaks) {
      float out = glm::length(glm::vec2(at.x, at.z) - peak.at) / peak.reach;
      height = std::max(height, peak.height * peakHeightAt(out));
    }
    return height;
  }

  // The way a compass direction points across the world, from its azimuth in degrees.
  glm::vec3 compass(float azimuth) const {
    glm::vec3 north = kPlace.north;
    glm::vec3 east = glm::cross(north, glm::vec3(0.0f, 1.0f, 0.0f));
    float a = glm::radians(azimuth);
    return north * std::cos(a) + east * std::sin(a);
  }

  // Flies the camera to one of the views the clouds are judged from.
  void view(std::size_t which) {
    view_ = which;
    const Peak& tallest = kPeaks.back();
    float among = clouds_.base + clouds_.thickness * 0.18f;
    switch (which) {
      case 0:  // standing on the floor, looking out toward the peaks and a little up
        camera_.setPosition({0.0f, kEyeHeight, 0.0f});
        camera_.face({0.1f, 0.22f, -1.0f});
        break;
      case 1: {  // on the tallest peak, looking back over the clouds and the lower peaks
        glm::vec3 summit(tallest.at.x, tallest.height + kEyeHeight, tallest.at.y);
        camera_.setPosition(summit);
        camera_.face(glm::vec3(kPeaks[1].at.x, clouds_.base, kPeaks[1].at.y) - summit);
        break;
      }
      case 2:  // inside the layer, level, at the height of most clouds' middles
        camera_.setPosition({0.0f, among, 0.0f});
        camera_.face({0.1f, 0.0f, -1.0f});
        break;
      case 3:  // as from an airliner
        camera_.setPosition({0.0f, 10000.0f, 0.0f});
        camera_.face({0.1f, -0.28f, -1.0f});
        break;
      default: {  // standing on the floor, facing the sun where it is now
        render::Scene scene;
        clock_.light(scene);
        glm::vec3 sun = scene.sunDirection;
        camera_.setPosition({0.0f, kEyeHeight, 0.0f});
        camera_.face({sun.x, std::max(sun.y, 0.0f) * 0.6f + 0.1f, sun.z});
        break;
      }
    }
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

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    camera_.place(scene.camera);
    scene.camera.nearPlane = 0.1f;
    scene.camera.farPlane = 2.0e7f;  // past the floor's edge
    clock_.light(scene);
    scene.models.push_back({floor_, glm::mat4(1.0f), floorColor_, render::Surface::Plain, matte_});
    if (showPeaks_) {
      for (const Peak& peak : kPeaks) {
        glm::mat4 placed = glm::translate(glm::mat4(1.0f), glm::vec3(peak.at.x, 0.0f, peak.at.y));
        placed = glm::scale(placed, glm::vec3(peak.reach, peak.height, peak.reach));
        scene.models.push_back({peak_, placed, floorColor_, render::Surface::Plain, matte_});
      }
    }
    if (showClouds_) {
      render::Clouds clouds = clouds_;
      clouds.quality.steps = static_cast<int>(std::lround(steps_));
      clouds.quality.sunSteps = static_cast<int>(std::lround(sunSteps_));
      clouds.noise = static_cast<render::Clouds::Noise>(noiseIndex());
      scene.clouds = clouds;
    }
  }

 private:
  static constexpr float kEyeHeight = 1.7f;  // meters the camera keeps above the ground

  kits::FlyCamera camera_;
  kits::SkyClock clock_;
  std::shared_ptr<const render::Mesh> floor_, peak_;
  std::shared_ptr<const render::Material> matte_;
  ui::Document* panel_ = nullptr;
  std::size_t view_ = 0;
  bool opened_ = false;  // whether the opening view has been flown to
  std::array<ButtonAction, kViews.size()> viewKeys_{};
  ButtonAction back_{}, forward_{}, pause_{}, clearer_{}, cloudier_{}, previous_{}, next_{}, nextNoise_{}, quit_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  float scrubSpeed_ = 2.0f;
  glm::vec3 floorColor_{0.18f};
  render::Clouds clouds_;
  float steps_ = 128.0f, sunSteps_ = 6.0f;  // the clouds' quality, as the debug menu's sliders hold it
  float windSpeed_ = 8.0f;
  float windFrom_ = 255.0f;
  float coverChange_ = 0.15f;
  float startView_ = 1.0f;
  float noise_ = 0.0f;  // which of kNoises, as the debug menu's choice holds it
  // The debug menu's.
  bool showClouds_ = true;
  bool showPeaks_ = true;
  bool showPanel_ = true;  // off, nothing is drawn over the sky
};

}  // namespace
}  // namespace archipelago::cloudlab

ARCHIPELAGO_ISLAND(cloudlab, "Cloud Lab", Demo, archipelago::cloudlab::CloudLab)
