// A demo of procedural generation: endless Earth-like land worked out from a seed, flown over under
// the real sky to as far as the air lets you see, with a new world on demand.

#include "landscape.hpp"

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/fly_camera.hpp>
#include <archipelago/kits/sky_clock.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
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
#note { color: #ffe29a; margin-top: 4dp; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #8893a0; }
</style>
</head>
<body>
<div id="panel"><div id="title">Procedural Generation Lab</div><div id="world"></div><div id="time"></div><div id="height"></div><div id="state"></div><div id="note"></div></div>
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
    tuning.bind("land.detail", detail_);
    tuning.bind("land.tint_tiles", tintTiles_);
    tuning.bind("scrub.hours_per_second", scrubSpeed_);

    Input& input = context.input();
    newWorld_ = input.addButton("new_world", {Key::N, ControllerButton::North});
    freeze_ = input.addButton("freeze_tiles", {Key::F});
    back_ = input.addButton("clock_back", {Key::LeftBracket, ControllerButton::LeftShoulder});
    forward_ = input.addButton("clock_forward", {Key::RightBracket, ControllerButton::RightShoulder});
    pause_ = input.addButton("clock_pause", {Key::Space, ControllerButton::South});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    DebugOptions& debug = context.debug();
    debug.section("World");
    debug.button("New world", [this] { wantsNewWorld_ = true; });
    debug.slider("Land detail", detail_, 1.0f, 12.0f, 0.5f);
    debug.toggle("Tint tiles by size", tintTiles_);
    debug.toggle("Freeze tiles", freezeTiles_);
    debug.toggle("Stitch tile edges", seams_.stitch);
    debug.toggle("Show skirts", seams_.showSkirts);
    tuning.bind("land.stitch_edges", seams_.stitch);
    tuning.bind("land.show_skirts", seams_.showSkirts);
    debug.slider("Field of view", fieldOfView_, 5.0f, 90.0f, 1.0f);
    tuning.bind("camera.field_of_view", fieldOfView_);
    debug.button("Report this view", [this] { reportWanted_ = true; });
    tuning.bind("start.set", startSet_);
    tuning.bind("start.x", start_.x);
    tuning.bind("start.y", start_.y);
    tuning.bind("start.z", start_.z);
    tuning.bind("start.yaw", startYaw_);
    tuning.bind("start.pitch", startPitch_);
    panel_ = &context.ui().load(kPanel);
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    // The first world, from the seed the tuning gives, with the camera looking over it at its
    // highest mountain near the middle.
    if (!land_) {
      land_ = std::make_unique<Landscape>(static_cast<std::uint32_t>(seed_));
      if (startSet_) {
        // A view reported earlier: the camera where it was, facing as it did.
        origin_ = glm::dvec2(start_.x, start_.z);
        camera_.setPosition({0.0f, start_.y, 0.0f});
        float yaw = glm::radians(startYaw_), pitch = glm::radians(startPitch_);
        camera_.face({std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)});
      } else {
        overlook();
      }
    }

    if (input.pressed(newWorld_)) wantsNewWorld_ = true;
    if (input.pressed(freeze_)) freezeTiles_ = !freezeTiles_;
    if (!next_) {
      // A new world from a random seed, or from one typed into the tuning file.
      auto seed = static_cast<std::uint32_t>(seed_);
      if (wantsNewWorld_) {
        wantsNewWorld_ = false;
        std::random_device random;
        seed = random() % 1000000u;
      }
      if (seed != land_->terrain().seed()) next_ = std::make_unique<Landscape>(seed);
    }

    if (input.pressed(pause_)) clock_.setRunning(!clock_.running());
    clock_.update(seconds);
    if (input.held(forward_)) clock_.scrub(seconds * scrubSpeed_);
    if (input.held(back_)) clock_.scrub(-seconds * scrubSpeed_);

    // Flying, never into the ground.
    glm::vec3 at = camera_.position();
    camera_.update(context, at.y - ground(at));
    at = camera_.position();
    camera_.setPosition({at.x, std::max(at.y, ground(at) + kClearance), at.z});
    at = camera_.position();
    // The camera stays near the point everything is drawn from, which moves with it, so it's as
    // precise anywhere in the endless world as at its middle: positions are kept to about seven
    // digits, and far out the camera's facing, and so the whole view, would jitter.
    if (std::abs(at.x) > kRecenter || std::abs(at.z) > kRecenter) {
      origin_ += glm::dvec2(at.x, at.z);
      camera_.setPosition({0.0f, at.y, 0.0f});
      at = camera_.position();
    }

    // The land for where the camera is now. A new world is made in the background while the old one
    // shows, and swapped in once it has all its detail here. Headless runs wait for every tile, so
    // what they show doesn't depend on the machine's speed.
    detail_ = std::clamp(detail_, 1.0f, 12.0f);
    auto bring = [&](Landscape& land) {
      land.update(world(at), detail_);
      while (!context.realTime() && !land.settled()) {
        land.waitForWork();
        land.update(world(at), detail_);
      }
    };
    if (next_) {
      bring(*next_);
      if (next_->settled()) {
        land_ = std::move(next_);
        seed_ = static_cast<float>(land_->terrain().seed());
      }
    }
    // Frozen, the tiles stay as they are wherever the camera goes, to tell what changes as tiles
    // change from what changes as the view moves.
    land_->setSeams(seams_);
    if (next_) next_->setSeams(seams_);
    if (!freezeTiles_) bring(*land_);

    float hour = clock_.hour();
    int whole = static_cast<int>(hour);
    int minutes = static_cast<int>((hour - static_cast<float>(whole)) * 60.0f);
    panel_->setText("world", std::format("World {}", land_->terrain().seed()));
    panel_->setText("time", std::format("{:02}:{:02}, {}", whole, minutes, clock_.running() ? "clock running" : "clock stopped"));
    panel_->setText("height", std::format("{:.0f} m above the sea, {:.0f} m above the ground", at.y, at.y - ground(at)));
    panel_->setText("state", next_ ? "Making a new world..." : "");
    if (reportWanted_) {
      reportWanted_ = false;
      panel_->setText("note", report(context, at));
      noteSeconds_ = kNoteSeconds;
    }
    noteSeconds_ -= seconds;
    if (noteSeconds_ < 0.0f) panel_->setText("note", "");
    panel_->setText("hint", input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);
  }

  // Nothing here has edges to smooth but the land's against the sky.
  bool antiAliasing() const override { return false; }

  void draw(IslandContext& context, render::Scene& scene) override {
    camera_.place(scene.camera);
    // Narrowed to look closely at something far off: the land stays as detailed as at the usual
    // width, since its detail goes by distance, so a narrow view shows it as it's drawn.
    scene.camera.verticalFov = glm::radians(std::clamp(fieldOfView_, 5.0f, 90.0f));
    scene.camera.nearPlane = 0.5f;
    scene.camera.farPlane = 2.0e7f;
    clock_.light(scene);

    // Only the tiles in view, or partly in it: the view is taken as the cone around its corners.
    glm::vec2 window = context.windowSize();
    float aspect = window.y > 0.0f ? window.x / window.y : 16.0f / 9.0f;
    float reach = std::atan(std::tan(scene.camera.verticalFov * 0.5f) * std::sqrt(1.0f + aspect * aspect));
    glm::vec3 eye = scene.camera.position;
    glm::vec3 forward = glm::normalize(scene.camera.target - eye);
    for (const Landscape::Shown& shown : land_->shown()) {
      const std::shared_ptr<const Tile>& tile = shown.tile;
      float size = tile->key.size();
      // Where the tile is from the point everything is drawn from.
      glm::vec2 corner(static_cast<double>(tile->key.x) * size - origin_.x, static_cast<double>(tile->key.z) * size - origin_.y);
      glm::vec3 middle(corner.x + size * 0.5f, (tile->lowest + tile->highest) * 0.5f, corner.y + size * 0.5f);
      float radius = 0.5f * std::sqrt(2.0f * size * size + (tile->highest - tile->lowest) * (tile->highest - tile->lowest));
      glm::vec3 toward = middle - eye;
      float distance = glm::length(toward);
      if (distance > radius) {
        float off = std::acos(std::clamp(glm::dot(toward / distance, forward), -1.0f, 1.0f));
        if (off > reach + std::asin(radius / distance)) continue;
      }
      glm::mat4 place = glm::translate(glm::mat4(1.0f), glm::vec3(corner.x, 0.0f, corner.y));
      glm::vec3 color(Tile::kBrightest);
      if (tintTiles_) color *= tint(tile->key);
      scene.models.push_back({shown.mesh, place, color, render::Surface::Plain, matte_});
    }
  }

 private:
  // Where a point the camera's near is in the world.
  glm::vec3 world(glm::vec3 near) const {
    return {static_cast<float>(origin_.x + near.x), near.y, static_cast<float>(origin_.y + near.z)};
  }
  float ground(glm::vec3 near) const {
    glm::vec3 at = world(near);
    return land_->terrain().height(at.x, at.z);
  }

  // A color for each tile size, from red for the finest round the hues, with a checker of lighter
  // and darker tiles so neighbors of one size stand apart.
  static glm::vec3 tint(TileKey key) {
    static constexpr glm::vec3 kHues[] = {{1.0f, 0.3f, 0.3f}, {1.0f, 0.7f, 0.25f}, {0.9f, 1.0f, 0.3f}, {0.35f, 1.0f, 0.4f},
                                          {0.3f, 0.9f, 1.0f}, {0.35f, 0.5f, 1.0f}, {0.8f, 0.4f, 1.0f}, {1.0f, 0.4f, 0.8f}};
    glm::vec3 hue = kHues[key.level % std::size(kHues)] * 2.0f;
    return (key.x + key.z) % 2 == 0 ? hue : hue * 0.6f;
  }

  // Sets the camera a few kilometers from the highest mountain within 10 km of the world's middle,
  // high over the land, facing it.
  void overlook() {
    const Terrain& terrain = land_->terrain();
    glm::vec3 summit(0.0f, terrain.height(0.0f, 0.0f), 0.0f);
    for (float z = -10000.0f; z <= 10000.0f; z += 200.0f) {
      for (float x = -10000.0f; x <= 10000.0f; x += 200.0f) {
        float h = terrain.height(x, z);
        if (h > summit.y) summit = {x, h, z};
      }
    }
    glm::vec2 away = glm::vec2(summit.x, summit.z);
    away = glm::length(away) > 1.0f ? -glm::normalize(away) : glm::vec2(0.0f, 1.0f);
    glm::vec2 spot = glm::vec2(summit.x, summit.z) + away * 7000.0f;
    glm::vec3 eye(spot.x, 0.0f, spot.y);
    eye.y = std::max(terrain.height(eye.x, eye.z) + 600.0f, summit.y * 0.6f);
    camera_.setPosition(eye);
    camera_.face(summit - eye);
  }

  // Writes down this view, everything needed to see it again, to a file in the system's temporary
  // folder, so a moment seen in play can be opened headless as it was: the world, where the camera
  // is and which way it faces, the time of day, the detail, and the window's size. Returns a line
  // saying where it went.
  std::string report(IslandContext& context, glm::vec3 near) const {
    glm::dvec2 at = origin_ + glm::dvec2(near.x, near.z);
    glm::vec3 facing = camera_.facing();
    float yaw = glm::degrees(std::atan2(facing.x, facing.z));
    float pitch = glm::degrees(std::asin(std::clamp(facing.y, -1.0f, 1.0f)));
    glm::vec2 window = context.windowSize();
    std::string tune = std::format(
        "--tune world.seed={} --tune land.detail={} --tune clock.start_hour={:.3f} --tune camera.field_of_view={} "
        "--tune land.stitch_edges={} --tune land.show_skirts={} --tune start.set=true --tune start.x={:.1f} "
        "--tune start.y={:.1f} --tune start.z={:.1f} --tune start.yaw={:.2f} --tune start.pitch={:.2f}",
        land_->terrain().seed(), detail_, clock_.hour(), fieldOfView_, seams_.stitch, seams_.showSkirts, at.x, near.y, at.y,
        yaw, pitch);
    std::string entry = std::format(
        "{:%Y-%m-%d %H:%M:%S}\n  world {}, {:.0f} m above the sea, {:.1f} km from the middle, facing {:.1f}° round and "
        "{:.1f}° up, {}° of view, at {:.2f} o'clock, detail {}, tiles {}{}, window {:.0f}x{:.0f}\n  {}\n\n",
        std::chrono::floor<std::chrono::seconds>(std::chrono::current_zone()->to_local(std::chrono::system_clock::now())),
        land_->terrain().seed(), near.y,
        glm::length(at) / 1000.0, yaw, pitch, fieldOfView_, clock_.hour(), detail_, freezeTiles_ ? "frozen" : "live",
        tintTiles_ ? ", tinted" : "", window.x, window.y, tune);
    std::filesystem::path file = std::filesystem::temp_directory_path() / "proclab-views.txt";
    std::ofstream(file, std::ios::app) << entry;
    return "View reported to " + file.string();
  }

  static constexpr float kClearance = 2.0f;  // meters the camera keeps above the ground
  static constexpr float kRecenter = 1000.0f;  // meters the camera goes from the drawing point before it moves

  kits::FlyCamera camera_;
  kits::SkyClock clock_;
  glm::dvec2 origin_{0.0};  // where in the world everything is drawn from, along x and z
  std::unique_ptr<Landscape> land_;  // the world shown
  std::unique_ptr<Landscape> next_;  // a new world being made, until it's ready to show
  std::shared_ptr<const render::Material> matte_ = std::make_shared<render::Material>(render::Material{.roughness = 0.95f});
  ui::Document* panel_ = nullptr;
  bool wantsNewWorld_ = false;
  bool tintTiles_ = false;
  bool freezeTiles_ = false;
  Tile::Seams seams_;
  ButtonAction newWorld_{}, freeze_{}, back_{}, forward_{}, pause_{}, quit_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  float seed_ = 1.0f;
  float detail_ = 4.0f;
  float scrubSpeed_ = 2.0f;
  float fieldOfView_ = 50.0f;  // degrees the view spans from top to bottom
  // A view to open on instead of the overlook, as "Report this view" writes it.
  bool startSet_ = false;
  glm::vec3 start_{0.0f};  // x and z in the world, y the height
  float startYaw_ = 0.0f, startPitch_ = 0.0f;  // degrees, yaw 0 facing along +z
  bool reportWanted_ = false;
  float noteSeconds_ = 0.0f;
  static constexpr float kNoteSeconds = 6.0f;
};

}  // namespace
}  // namespace archipelago::proclab

ARCHIPELAGO_ISLAND(proclab, "Procedural Generation Lab", Demo, archipelago::proclab::ProcLab)
