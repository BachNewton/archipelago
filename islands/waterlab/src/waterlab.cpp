// A demo of water: the Gulf of Finland off Helsinki as open sea, or against five plain test shores
// along one coast, with nautical markers standing in it, under the real sky, the clock and the wind set by hand.

#include "coast.hpp"
#include "markers.hpp"

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/fly_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <glm/gtc/matrix_transform.hpp>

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
#from, #fetchline, #shore { color: #c8d2dc; }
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
<div id="wind"></div><div id="from"></div><div id="fetchline"></div><div id="shore"></div><div id="state"></div></div>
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
<div class="label">Fetch: open water upwind, km</div>
<input type="range" id="fetch" min="-0.3" max="2.3" step="0.01" value="1.48"/>
<div class="scale"><span>0.5</span><span>2</span><span>10</span><span>50</span><span>200</span></div>
</div>
</div>
<div id="hint"></div>
</body>
</rml>
)";

constexpr const char* kPlaceName = "off Helsinki";

constexpr char kKeyboardHint[] =
    "WASD to fly, Q E to sink and rise, Shift faster · Right mouse button or arrows to look · 1 to 5 for each shore, Tab for where from · "
    "Time [ ], wind - =, wind's way , ., fetch 9 0 · Space stops the clock · Esc to leave";
constexpr char kControllerHint[] =
    "Left stick to fly, triggers to sink and rise · Right stick to look · D-pad left and right for each shore, Start for where from, up and down "
    "for the wind · X and Y turn the wind · B for a longer fetch · LB and RB run the clock, A stops it · Back to leave";

constexpr char kBoatKeyboardHint[] = "Right mouse button or arrows to look · Time [ ], wind - =, wind's way , . · Esc to leave";
constexpr char kBoatControllerHint[] = "Right stick to look · D-pad up and down for the wind, X and Y turn it · LB and RB run the clock · Back to leave";

// A compass direction's name, such as "WSW", from its azimuth in degrees.
const char* compassName(float azimuth) {
  static constexpr const char* kPoints[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                            "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
  int point = static_cast<int>(std::floor(std::fmod(azimuth + 360.0f + 11.25f, 360.0f) / 22.5f)) % 16;
  return kPoints[point];
}

// The next of a few fetches, from a sound among islands to the open Gulf, after the one given;
// past the longest, back to the shortest.
float nextFetch(float km) {
  for (float step : {1.0f, 3.0f, 10.0f, 30.0f, 100.0f, 200.0f}) {
    if (step > km * 1.01f) return step;
  }
  return 1.0f;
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
    tuning.bind("water.fetch_km", fetchKm_);
    tuning.bind("ground.color", groundColor_);
    tuning.bind("water.crest_light", crestLight_);
    tuning.bind("whitecaps.amount", whitecaps_.amount);
    tuning.bind("whitecaps.fade", whitecaps_.fade);
    tuning.bind("whitecaps.albedo", whitecaps_.albedo);
    tuning.bind("whitecaps.glow", whitecaps_.glow);
    tuning.bind("whitecaps.glow_color", whitecaps_.glowColor);
    tuning.bind("whitecaps.softness", whitecaps_.softness);
    // The debug menu's water lines, as tuning too, so a headless run can set them with --tune.
    tuning.bind("debug.view", view_);
    tuning.bind("debug.main_waves", parts_.patches[0]);
    tuning.bind("debug.middle_waves", parts_.patches[1]);
    tuning.bind("debug.ripples", parts_.patches[2]);
    tuning.bind("debug.finest", parts_.finest);
    tuning.bind("debug.sideways", parts_.sideways);
    tuning.bind("debug.lean", parts_.lean);
    tuning.bind("debug.gusts", parts_.gusts);
    tuning.bind("debug.steepening", parts_.steepening);
    tuning.bind("debug.foam", parts_.foam);
    tuning.bind("debug.white_water", parts_.whiteWater);
    tuning.bind("debug.body", parts_.body);
    tuning.bind("debug.clumps", parts_.clumps);
    tuning.bind("debug.shore", parts_.shore);
    tuning.bind("debug.scale", showScale_);
    tuning.bind("debug.land", showLand_);
    tuning.bind("debug.one_wave", parts_.oneWave);
    tuning.bind("debug.whitecap", whitecap_);
    tuning.bind("debug.stand_back", standBack_);
    tuning.bind("debug.spilling", parts_.spilling);
    tuning.bind("debug.boat", boatShown_);
    tuning.bind("debug.from", from_);
    DebugOptions& debug = context.debug();
    debug.section("Water");
    debug.choice("View", view_, {"Lit", "Clay", "Height", "Foam", "Breaking", "Wireframe"});
    debug.toggle("Main waves", parts_.patches[0]);
    debug.toggle("Middle waves", parts_.patches[1]);
    debug.toggle("Small ripples", parts_.patches[2]);
    debug.toggle("Finest ripples (near)", parts_.finest);
    debug.toggle("Sideways push toward crests", parts_.sideways);
    debug.toggle("Lean downwind", parts_.lean);
    debug.toggle("Gusts", parts_.gusts);
    debug.toggle("Breaking crests steepen", parts_.steepening);
    debug.toggle("Foam left behind", parts_.foam);
    debug.toggle("White water on breaking crests", parts_.whiteWater);
    debug.toggle("Body of the white water", parts_.body);
    debug.toggle("Clumps of white water", parts_.clumps);
    debug.toggle("Water flowing over the shore", parts_.shore);
    debug.toggle("On a boat", boatShown_);
    debug.toggle("Scale poles", showScale_);
    debug.toggle("Land", showLand_);
    debug.choice("Shores seen from", from_, {"Over the water", "Standing at the waterline", "Crouching at it", "Mid distance", "A boat far out", "Above"});
    debug.toggle("One wave, breaking over and over", parts_.oneWave);
    debug.choice("White water", whitecap_, {"Pattern", "Painted", "Thick", "Thick with spray", "Spilling"});
    // The coast faces the open sea at its azimuth, so north is that far round from the sea's way.
    float turn = glm::radians(seaAzimuth_ - 180.0f);
    north_ = glm::vec3(std::sin(turn), 0.0f, std::cos(turn));
    clock_.start(context, {.north = north_});
    landShown_ = showLand_;
    oneWaveShown_ = parts_.oneWave;
    fromShown_ = from_;
    view(showLand_ || parts_.oneWave ? 0 : kPolesShore);

    Input& input = context.input();
    back_ = input.addButton("clock_back", {Key::LeftBracket, ControllerButton::LeftShoulder});
    forward_ = input.addButton("clock_forward", {Key::RightBracket, ControllerButton::RightShoulder});
    pause_ = input.addButton("clock_pause", {Key::Space, ControllerButton::South});
    calmer_ = input.addButton("wind_down", {Key::Minus, ControllerButton::DpadDown});
    windier_ = input.addButton("wind_up", {Key::Equals, ControllerButton::DpadUp});
    windLeft_ = input.addButton("wind_turn_left", {Key::Comma, ControllerButton::West});
    windRight_ = input.addButton("wind_turn_right", {Key::Period, ControllerButton::North});
    shorterFetch_ = input.addButton("fetch_shorter", {Key::Digit9});
    longerFetch_ = input.addButton("fetch_longer", {Key::Digit0});
    nextFetch_ = input.addButton("fetch_next", {ControllerButton::East});
    previous_ = input.addButton("shore_previous", {ControllerButton::DpadLeft});
    next_ = input.addButton("shore_next", {ControllerButton::DpadRight});
    constexpr Key kDigits[] = {Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5};
    for (std::size_t i = 0; i < shoreKeys_.size(); ++i) {
      shoreKeys_[i] = input.addButton(std::format("shore_{}", i + 1), {kDigits[i]});
    }
    nextFrom_ = input.addButton("shore_from", {Key::Tab, ControllerButton::Start});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    panel_ = &context.ui().load(kPanel);
    markers_ = makeMarkers();
    boat_ = makeBoat();
    // Looking out over the rail, and a little down.
    if (onBoat()) camera_.face(outward() + glm::vec3(0.0f, -0.07f, 0.0f));
    // The shapes are fully matte: a sheen would catch a low sun and shine up through the shallows.
    // All they say of themselves is whether water soaks into them or runs off.
    auto matte = std::make_shared<render::Material>();
    matte->roughness = 1.0f;
    matte_ = matte;
    auto sand = std::make_shared<render::Material>(*matte);
    sand->soak = 1.0f;
    sand_ = sand;
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    if (input.pressed(pause_)) clock_.setRunning(!clock_.running());
    if (input.pressed(nextFrom_)) from_ = std::fmod(std::round(from_) + 1.0f, static_cast<float>(kFromCount));
    if (landShown_ != showLand_ || oneWaveShown_ != parts_.oneWave || fromShown_ != from_) {
      landShown_ = showLand_;
      oneWaveShown_ = parts_.oneWave;
      fromShown_ = from_;
      view(shore_);
    }
    if (onBoat() != wasOnBoat_) {
      wasOnBoat_ = onBoat();
      if (wasOnBoat_) camera_.face(outward() + glm::vec3(0.0f, -0.07f, 0.0f));
      else view(shore_);
    }
    if (!onBoat()) {
      for (std::size_t i = 0; i < shoreKeys_.size(); ++i) {
        if (input.pressed(shoreKeys_[i])) view(i);
      }
      if (input.pressed(previous_)) view((shore_ + Coast::kShores.size() - 1) % Coast::kShores.size());
      if (input.pressed(next_)) view((shore_ + 1) % Coast::kShores.size());
    }
    // Flying, never below the ground or into the waves; on the boat, standing where it is.
    glm::vec3 at = camera_.position();
    float below = std::max(ground(at), 0.0f);
    camera_.update(context, at.y - below);
    at = camera_.position();
    // Over the shallows the waves stand no higher than the water is deep, and on land there are none.
    float waves = std::min(water().waveHeight(), std::max(-0.8f * ground(at), 0.0f));
    camera_.setPosition({at.x, std::max(at.y, std::max(ground(at), waves) + kClearance), at.z});
    if (onBoat()) camera_.setPosition(glm::vec3(boatAt() * glm::vec4(Boat::kEye, 1.0f)));
    clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);
    if (input.held(windier_)) windSpeed_ += seconds * windChange_;
    if (input.held(calmer_)) windSpeed_ -= seconds * windChange_;
    if (input.held(windRight_)) windFrom_ += seconds * windTurn_;
    if (input.held(windLeft_)) windFrom_ -= seconds * windTurn_;
    // The fetch changes by a share of itself, as it spans hundreds of meters to hundreds of km.
    if (input.held(longerFetch_)) fetchKm_ *= std::exp(seconds);
    if (input.held(shorterFetch_)) fetchKm_ *= std::exp(-seconds);
    if (input.pressed(nextFetch_)) fetchKm_ = nextFetch(fetchKm_);
    for (const std::string& id : panel_->takeChanges()) {
      if (id == "clock") clock_.setHour(panel_->value("clock"));
      if (id == "windspeed") windSpeed_ = panel_->value("windspeed");
      if (id == "windfrom") windFrom_ = panel_->value("windfrom");
      if (id == "fetch") fetchKm_ = std::pow(10.0f, panel_->value("fetch"));
    }
    fetchKm_ = std::clamp(fetchKm_, 0.5f, 200.0f);
    windSpeed_ = std::clamp(windSpeed_, 0.0f, 32.0f);
    windFrom_ = std::fmod(windFrom_ + 360.0f, 360.0f);
    // The waves move on whether the clock runs or not.
    waterTime_ += seconds;

    float hour = clock_.hour();
    panel_->setValue("clock", std::round(hour * 100.0f) / 100.0f);
    panel_->setValue("windspeed", std::round(windSpeed_ * 10.0f) / 10.0f);
    panel_->setValue("windfrom", std::round(windFrom_));
    panel_->setValue("fetch", std::round(std::log10(fetchKm_) * 100.0f) / 100.0f);
    panel_->setText("fetchline", std::format("over {:.{}f} km of open water", fetchKm_, fetchKm_ < 10.0f ? 1 : 0));
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("time", std::format("{:02}:{:02}", whole, minutes));
    panel_->setText("date", dateLine());
    panel_->setText("place", placeLine());
    panel_->setText("wind", std::format("Wind {:.1f} m/s, {}", windSpeed_, windName(windSpeed_)));
    panel_->setText("from", std::format("from {} ({:.0f}°)", compassName(windFrom_), windFrom_));
    panel_->setText("shore", showLand_ ? std::format("Shore {}: {}", shore_ + 1, Coast::kShores[shore_].name) : std::string("Open sea, no land"));
    panel_->setText("state", clock_.running() ? std::format("clock running, a day in {:.0f} minutes", clock_.dayMinutes()) : "clock stopped");
    // On the boat only the sea shows, once the hint has been up a while.
    bool controller = input.lastDevice() == Device::Controller;
    panel_->setStyle("side", "display", onBoat() ? "none" : "block");
    if (onBoat()) {
      panel_->setText("hint", waterTime_ > kHintSeconds ? "" : controller ? kBoatControllerHint : kBoatKeyboardHint);
    } else {
      panel_->setText("hint", controller ? kControllerHint : kKeyboardHint);
    }
  }

  // The water, as the sliders set it. The wind blows from its compass direction, so toward the
  // opposite one.
  render::Water water() const {
    glm::vec3 toward = -compass(windFrom_);
    render::Water water;
    water.time = waterTime_;
    water.wind = glm::vec2(toward.x, toward.z) * windSpeed_;
    water.fetch = fetchKm_ * 1000.0f;
    water.absorption = absorption_;
    water.scattering = scattering_;
    water.whitecaps = whitecaps_;
    water.crestLight = crestLight_;
    if (showLand_) water.ground = coast_.heights();
    water.debug = parts_;
    water.debug.view = static_cast<render::Water::Debug::View>(std::clamp(static_cast<int>(std::lround(view_)), 0, 5));
    water.debug.oneWaveAt = kOneWaveAt;
    water.debug.whitecap = static_cast<render::Water::Debug::Whitecap>(std::clamp(static_cast<int>(std::lround(whitecap_)), 0, 4));
    return water;
  }

  // Standing on the boat: on the open sea alone, not beside the one wave or the shores.
  bool onBoat() const { return boatShown_ && !parts_.oneWave && !showLand_; }

  // The way out over the boat's rail: some way round from where the wind blows from, so the waves
  // come in from ahead and to the left, showing their fronts.
  glm::vec3 outward() const { return compass(kBoatFaces); }

  // The boat's place in the world: out on the open sea, heaving, rolling and pitching about as
  // slowly as the main waves pass, the more the higher they are, never quite evenly.
  glm::mat4 boatAt() const {
    float height = water().waveHeight();
    float peak = 22.0f * std::cbrt(96.2f / std::max(windSpeed_ * fetchKm_ * 1000.0f, 1.0f));
    float t = waterTime_ * std::clamp(peak, 0.5f, 2.0f);
    float rough = std::min(height / 2.0f, 2.0f);
    float heave = rough * (0.22f * std::sin(t * 0.93f) + 0.12f * std::sin(t * 0.61f + 1.7f));
    float roll = glm::radians(rough * (1.5f * std::sin(t * 0.88f + 0.6f) + 0.8f * std::sin(t * 1.27f + 2.1f)));
    float pitch = glm::radians(rough * (0.8f * std::sin(t * 0.74f + 2.6f) + 0.4f * std::sin(t * 1.13f)));
    glm::vec3 out = outward();
    glm::mat4 at = glm::translate(glm::mat4(1.0f), glm::vec3(kBoatPlace.x, heave, kBoatPlace.y));
    at = glm::rotate(at, std::atan2(-out.x, -out.z), glm::vec3(0.0f, 1.0f, 0.0f));
    at = glm::rotate(at, roll, glm::vec3(1.0f, 0.0f, 0.0f));
    return glm::rotate(at, pitch, glm::vec3(0.0f, 0.0f, 1.0f));
  }

  // The ground's height under a point, or none to speak of with the land taken away.
  float ground(glm::vec3 at) const { return showLand_ ? coast_.height(at.x, at.z) : -1000.0f; }

  // Flies the camera to look at a shore from over the water, off to one side, so its slope and its
  // waterline both show; or, with the land taken away, out to sea from there.
  void view(std::size_t shore) {
    shore_ = shore;
    float x = Coast::kShores[shore].x;
    if (parts_.oneWave) {
      // Around the spot where the one wave breaks: ahead of it and to one side, square to the side,
      // ahead of it, behind it, and high over it. How far downwind, to the side and up.
      static constexpr std::array<glm::vec3, Coast::kShores.size()> kFrom{
          {{24.0f, 13.0f, 4.5f}, {4.0f, 24.0f, 3.5f}, {30.0f, 1.0f, 4.5f}, {-26.0f, 9.0f, 7.0f}, {8.0f, 10.0f, 26.0f}}};
      glm::vec3 along = -compass(windFrom_), side(-along.z, 0.0f, along.x);
      glm::vec3 spot(kOneWaveAt.x, 0.0f, kOneWaveAt.y);
      // From the same way but further off and higher, as from a ship's deck, by `debug.stand_back` times.
      glm::vec3 from = kFrom[shore] * std::max(standBack_, 0.1f);
      glm::vec3 eye = spot + along * from.x + side * from.y + glm::vec3(0.0f, from.z, 0.0f);
      camera_.setPosition(eye);
      camera_.face(spot + along * 3.0f + glm::vec3(0.0f, 0.8f, 0.0f) - eye);
      return;
    }
    if (!showLand_) {
      glm::vec3 eye(x + 16.0f, 4.0f, -4.0f);
      camera_.setPosition(eye);
      camera_.face(glm::vec3(x, 0.5f, -50.0f) - eye);
      return;
    }
    // Where the ground comes up through a height on the way inland from the calm waterline.
    auto inland = [&](float along, float height) {
      float z = -2.0f;
      while (z < 20.0f && coast_.bed(along, z) < height) z += 0.05f;
      return z;
    };
    glm::vec3 eye(x + 16.0f, 3.0f, -18.0f), target(x, 0.3f, -1.0f);
    switch (static_cast<int>(std::lround(from_))) {
      case 1: {
        // Standing where the waves wash, eyes 1.7 m up, looking down at the water about the feet; on
        // the rock face, from its top, down at its foot.
        float z = inland(x + 1.0f, 0.02f + 0.03f * water().waveHeight());
        bool face = coast_.height(x + 1.0f, z + 0.6f) > 2.0f;
        if (face) z = inland(x + 1.0f, 3.4f);  // at the brink
        eye = glm::vec3(x + 1.0f, coast_.height(x + 1.0f, z) + 1.7f, z);
        target = face ? glm::vec3(x + 1.5f, -0.5f, z - 2.4f) : glm::vec3(x + 1.7f, coast_.height(x + 1.7f, z - 1.1f), z - 1.1f);
        break;
      }
      case 2: {
        // Crouching by the water, looking along the shore.
        float z = inland(x - 5.0f, 0.05f + 0.05f * water().waveHeight());
        bool face = coast_.height(x - 5.0f, z + 0.6f) > 2.0f;
        if (face) z = inland(x - 5.0f, 3.4f);
        eye = glm::vec3(x - 5.0f, coast_.height(x - 5.0f, z) + 0.55f, z);
        target = glm::vec3(x + 4.0f, face ? -1.0f : 0.0f, face ? z - 2.6f : z - 3.0f);
        break;
      }
      case 3:
        eye = glm::vec3(x + 12.0f, 5.0f, -42.0f);
        target = glm::vec3(x, 0.0f, 0.0f);
        break;
      case 4:
        // From a boat's deck a few hundred meters off, the whole coast across the view.
        eye = glm::vec3(0.25f * x, 4.0f, -220.0f);
        target = glm::vec3(0.25f * x, 2.0f, 0.0f);
        break;
      case 5:
        eye = glm::vec3(x, 34.0f, -7.0f);
        target = glm::vec3(x, 0.0f, -6.6f);
        break;
      default: break;
    }
    camera_.setPosition(eye);
    camera_.face(target - eye);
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
    if (onBoat()) {
      // The camera leans with the deck.
      glm::mat4 boat = boatAt();
      glm::vec3 out = outward();
      glm::mat3 lean = glm::mat3(boat) * glm::transpose(glm::mat3(glm::rotate(glm::mat4(1.0f), std::atan2(-out.x, -out.z), glm::vec3(0.0f, 1.0f, 0.0f))));
      scene.camera.target = scene.camera.position + lean * camera_.facing();
      scene.camera.up = lean * glm::vec3(0.0f, 1.0f, 0.0f);
      for (const glm::mat4& tube : boat_.tubes) scene.models.push_back({boat_.tube, boat * tube, glm::vec3(1.0f)});
      for (render::Box box : boat_.boxes) {
        box.transform = boat * box.transform;
        scene.boxes.push_back(box);
      }
    }
    scene.camera.nearPlane = 0.1f;
    scene.camera.farPlane = 2.0e7f;  // past the edges of the water and the land

    clock_.light(scene);
    scene.shadows = true;
    scene.shadowDistance = 40.0f;

    if (showLand_) {
      scene.models.push_back({coast_.sand(), glm::mat4(1.0f), groundColor_ * kSandTone, render::Surface::Plain, sand_});
      scene.models.push_back({coast_.rock(), glm::mat4(1.0f), groundColor_, render::Surface::Plain, matte_});
      scene.models.push_back({coast_.boulders(), glm::mat4(1.0f), groundColor_, render::Surface::Plain, matte_});
    }
    scene.models.push_back({markers_.mesh, glm::mat4(1.0f), glm::vec3(1.0f)});
    if (showScale_) scene.models.push_back({markers_.scale, glm::mat4(1.0f), glm::vec3(1.0f)});
    scene.boxes.insert(scene.boxes.end(), markers_.boxes.begin(), markers_.boxes.end());

    scene.water = water();
  }

 private:
  static constexpr float kBoatFaces = 290.0f;  // degrees from north toward east
  static constexpr glm::vec2 kBoatPlace{0.0f, -1500.0f};  // clear of the markers
  static constexpr float kHintSeconds = 10.0f;
  static constexpr float kClearance = 0.5f;  // meters the camera keeps above the ground and the waves
  static constexpr std::size_t kPolesShore = 2;  // the rock face, which the scale poles stand off

  Coast coast_;
  Markers markers_;
  Boat boat_;
  bool boatShown_ = true;
  bool wasOnBoat_ = true;  // as it was last frame, to look the right way when it changes
  bool showScale_ = false;  // the poles and person for scale
  bool showLand_ = false;  // off while the open sea is judged, as the water behaves differently near ground
  static constexpr glm::vec2 kOneWaveAt{0.0f, -400.0f};  // clear of the markers and the poles
  bool oneWaveShown_ = false;  // as it was last frame, as with the land
  bool landShown_ = false;  // as it was last frame, to look the right way when it changes
  std::shared_ptr<const render::Material> matte_, sand_;
  static constexpr float kSandTone = 1.35f;  // the sand's grey against the rock's, so the two tell apart
  kits::FlyCamera camera_;
  kits::SkyClock clock_;
  ui::Document* panel_ = nullptr;
  std::size_t shore_ = 0;
  std::array<ButtonAction, Coast::kShores.size()> shoreKeys_{};
  ButtonAction back_{}, forward_{}, pause_{}, calmer_{}, windier_{}, windLeft_{}, windRight_{}, shorterFetch_{}, longerFetch_{}, nextFetch_{},
      previous_{}, next_{}, nextFrom_{}, quit_{};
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
  float fetchKm_ = 30.0f;
  glm::vec3 groundColor_{0.18f};
  render::Water::Whitecaps whitecaps_;
  float crestLight_ = 1.0f;
  // The debug menu's: how the water's drawn, by the index of its view, and which of its parts.
  float view_ = 0.0f;
  float whitecap_ = 4.0f;  // and how its white water is made
  float standBack_ = 1.0f;  // how many times further off the one wave's views stand
  // Where the shores are seen from: over the water, standing at the waterline, crouching at it,
  // from mid distance, from a boat far out, or from above.
  static constexpr int kFromCount = 6;
  float from_ = 0.0f;
  float fromShown_ = 0.0f;  // as it was last frame, as with the land
  render::Water::Debug parts_;
};

}  // namespace
}  // namespace archipelago::waterlab

ARCHIPELAGO_ISLAND(waterlab, "Water Lab", Demo, archipelago::waterlab::WaterLab)
