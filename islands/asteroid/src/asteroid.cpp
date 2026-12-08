// A tech demo of destructible environments: an asteroid in empty space, to orbit and shoot with
// explosive lasers.

#include "fracture.hpp"

#include <archipelago/engine/island.hpp>
#include <archipelago/geometry/convex.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <future>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <numbers>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace archipelago::asteroid {
namespace {

using namespace input;

constexpr char kHud[] = R"(<rml><head><style>
body { width: 100%; height: 100%; color: #e8edf2; }
#crosshair { position: absolute; left: 50%; top: 50%; width: 0; height: 0; display: none; }
#crosshair.shown { display: block; }
.bar { position: absolute; background-color: #ffffffd8; }
#left { left: -14dp; top: -1dp; width: 9dp; height: 2dp; }
#right { left: 5dp; top: -1dp; width: 9dp; height: 2dp; }
#up { left: -1dp; top: -14dp; width: 2dp; height: 9dp; }
#down { left: -1dp; top: 5dp; width: 2dp; height: 9dp; }
#count { position: absolute; left: 18dp; top: 14dp; font-size: 14dp; color: #c8d2dc; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; font-size: 13dp; color: #8893a0; }
</style></head><body>
<div id="crosshair"><div class="bar" id="left"></div><div class="bar" id="right"></div><div class="bar" id="up"></div><div class="bar" id="down"></div></div>
<div id="count"></div>
<div id="hint"></div>
</body></rml>)";

constexpr char kKeyboardHint[] =
    "WASD to fly · Space and Shift for up and down · Hold the right mouse button to turn · Click to fire · "
    "R for a new asteroid · Esc to leave";
constexpr char kControllerHint[] =
    "Left stick to fly · Bumpers for up and down · Right stick to turn · RT to fire · Start for a new asteroid · "
    "Back to leave";

constexpr float kLaserReach = 1000.0f;
constexpr float kBeamSeconds = 0.09f;
constexpr float kFlashSeconds = 0.45f;

class Random {
 public:
  Random() : engine_(std::random_device{}()) {}

  // Starts the same sequence again, so what's made from it comes out the same.
  void restart(std::uint32_t seed) { engine_.seed(seed); }

  float between(float low, float high) { return std::uniform_real_distribution<float>(low, high)(engine_); }
  int between(int low, int high) { return std::uniform_int_distribution<int>(low, high)(engine_); }
  // A direction, every one equally likely.
  glm::vec3 direction() {
    float z = between(-1.0f, 1.0f);
    float angle = between(0.0f, 2.0f * std::numbers::pi_v<float>);
    float ring = std::sqrt(1.0f - z * z);
    return {ring * std::cos(angle), ring * std::sin(angle), z};
  }
  glm::quat rotation() { return glm::angleAxis(between(0.0f, 2.0f * std::numbers::pi_v<float>), direction()); }

 private:
  std::mt19937 engine_;
};

// A lump: the convex hull of points scattered over a rough ellipsoid.
std::optional<geometry::Convex> lump(Random& random, glm::vec3 center, glm::vec3 radii, glm::quat turn, int points,
                                     float roughness) {
  std::vector<glm::vec3> scattered;
  scattered.reserve(static_cast<std::size_t>(points));
  for (int i = 0; i < points; ++i) {
    scattered.push_back(center + turn * (random.direction() * radii * random.between(1.0f - roughness, 1.0f)));
  }
  return geometry::convexHull(scattered);
}

// A test cube, `size` on a side, to see how breaking works with the asteroid's shape out of the way.
Parts makeCube(float size) {
  std::vector<glm::vec3> corners;
  for (int i = 0; i < 8; ++i) corners.push_back(glm::vec3(i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f, i & 4 ? 0.5f : -0.5f) * size);
  std::optional<geometry::Convex> cube = geometry::convexHull(corners);
  return cube ? Parts{std::move(*cube)} : Parts{};
}

// A new asteroid: a rough solid with craters blasted into it, the same way the laser breaks it.
Parts makeRock(Random& random, float size) {
  glm::vec3 radii = size * glm::vec3(random.between(1.0f, 1.3f), random.between(0.75f, 1.0f), random.between(0.6f, 0.85f));
  std::optional<geometry::Convex> body = lump(random, glm::vec3(0.0f), radii, random.rotation(), 120, 0.3f);
  if (!body) return {};
  Parts rock{std::move(*body)};
  int craters = random.between(6, 10);
  for (int i = 0; i < craters; ++i) {
    // A crater where the rock reaches furthest in a random direction.
    glm::vec3 direction = random.direction();
    glm::vec3 hit(0.0f);
    float furthest = -std::numeric_limits<float>::max();
    for (const geometry::Convex& part : rock) {
      for (glm::vec3 corner : part.corners) {
        if (glm::dot(corner, direction) > furthest) {
          furthest = glm::dot(corner, direction);
          hit = corner;
        }
      }
    }
    // A blast with just the energy for a crater of the size wanted; its pieces are blown away, so
    // they're kept coarse.
    float craterRadius = size * random.between(0.2f, 0.45f);
    constexpr float kStrength = 1.0e5f;
    Blast crater{.energy = kStrength * 2.0f / 3.0f * std::numbers::pi_v<float> * craterRadius * craterRadius * craterRadius,
                 .strength = kStrength,
                 .smallest = craterRadius / 3.0f};
    std::optional<Breakup> breakup = breakUp(rock, {}, hit, direction, crater, static_cast<std::uint32_t>(random.between(0, 1 << 30)));
    if (!breakup) continue;
    // What's blown out is gone; the biggest piece left is the asteroid.
    Parts* biggest = nullptr;
    float biggestSize = 0.0f;
    for (Breakup::Group& group : breakup->groups) {
      if (group.fragment) continue;
      float groupSize = sizeOf(group.parts);
      if (groupSize > biggestSize) {
        biggestSize = groupSize;
        biggest = &group.parts;
      }
    }
    if (biggest) rock = std::move(*biggest);
  }
  // Craters side by side can leave walls between them thinner than rock would stand: those go,
  // and the biggest piece still holding together is the asteroid.
  std::erase_if(rock, [](const geometry::Convex& part) {
    glm::vec3 middle = geometry::centroid(part);
    float reach = 0.0f;
    for (glm::vec3 corner : part.corners) reach = std::max(reach, glm::length(corner - middle));
    return geometry::volume(part) < 0.2f * reach * reach * reach;
  });
  Parts largest;
  float largestSize = 0.0f;
  for (Parts& group : connectedGroups(std::move(rock))) {
    float groupSize = sizeOf(group);
    if (groupSize > largestSize) {
      largestSize = groupSize;
      largest = std::move(group);
    }
  }
  return largest;
}

// A rock's flaws: a few old cracks at random, each a disc a good part of the rock's size, centered
// somewhere inside it and facing any way.
std::vector<Flaw> makeFlaws(Random& random, const Parts& rock, float size) {
  std::vector<Flaw> flaws;
  if (rock.empty()) return flaws;
  float total = 0.0f;
  for (const geometry::Convex& part : rock) total += geometry::volume(part);
  int count = random.between(3, 6);
  for (int i = 0; i < count; ++i) {
    // A part picked by its volume, and a point inside it: its corners mixed in random amounts.
    float pick = random.between(0.0f, total);
    const geometry::Convex* part = &rock.front();
    for (const geometry::Convex& candidate : rock) {
      pick -= geometry::volume(candidate);
      part = &candidate;
      if (pick <= 0.0f) break;
    }
    glm::vec3 center(0.0f);
    float weights = 0.0f;
    for (glm::vec3 corner : part->corners) {
      float weight = random.between(0.0f, 1.0f);
      center += corner * weight;
      weights += weight;
    }
    flaws.push_back({center / std::max(weights, 1e-6f), random.direction(), size * random.between(0.35f, 0.8f)});
  }
  return flaws;
}

// "1,234,567"
std::string withCommas(long long value) {
  std::string digits = std::to_string(value);
  for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), ",");
  return digits;
}

std::string massText(float kilograms) {
  if (kilograms >= 1000.0f) return withCommas(std::llround(kilograms / 1000.0f)) + " t";
  return withCommas(std::llround(kilograms)) + " kg";
}

// One body of rock: the asteroid, or anything broken off it.
struct Piece {
  physics::Body body;
  Parts parts;
  std::shared_ptr<const render::Mesh> mesh;
  float mass = 0.0f;
  bool breaking = false;  // a blast's breakup is being worked out
  std::vector<Flaw> flaws;  // in the piece's own space
  std::vector<std::shared_ptr<const render::Mesh>> partMeshes;  // one a part, made when first shown apart
};

// A piece made away from the frame, ready to become a body: its parts, and the physics shape and
// mesh built from them.
struct Ready {
  Parts parts;
  physics::HullsShape shape;
  std::shared_ptr<const render::Mesh> mesh;
  bool fragment;
  std::vector<Flaw> flaws;
  std::size_t group = 0;  // which of the breakup's groups it is
};

struct ReadyBreakup {
  std::vector<Ready> pieces;
  std::vector<Breakup::Crack> cracks;
  glm::vec3 center;  // the blast's center, in the old piece's space
  std::vector<glm::vec3> points;  // what the rock was split by, in the old piece's space
  int fragmentPoints = 0;
};

// Everything slow about a break, done on another thread: the breakup, and every new piece's shape and mesh.
std::optional<ReadyBreakup> prepareBreak(const Parts& parts, const std::vector<Flaw>& flaws, glm::vec3 hit, glm::vec3 normal,
                                         const Blast& settings, std::uint32_t seed, float density) {
  std::optional<Breakup> breakup = breakUp(parts, flaws, hit, normal, settings, seed);
  if (!breakup) return std::nullopt;
  ReadyBreakup ready{{}, std::move(breakup->cracks), breakup->center, std::move(breakup->points), breakup->fragmentPoints};
  for (std::size_t index = 0; index < breakup->groups.size(); ++index) {
    Breakup::Group& group = breakup->groups[index];
    std::vector<std::vector<glm::vec3>> corners;
    corners.reserve(group.parts.size());
    for (const geometry::Convex& part : group.parts) corners.push_back(part.corners);
    std::optional<physics::HullsShape> shape = physics::World::buildHulls(corners, density);
    if (!shape) continue;
    std::shared_ptr<const render::Mesh> mesh = meshOf(group.parts);
    ready.pieces.push_back({std::move(group.parts), std::move(*shape), std::move(mesh), group.fragment, std::move(group.flaws), index});
  }
  return ready;
}

// A blast's breakup, worked out away from the frame, waiting to be applied to its piece.
struct PendingBreak {
  std::uint32_t body;
  glm::vec3 hit;     // in the piece's space
  glm::vec3 normal;  // in the piece's space
  std::future<std::optional<ReadyBreakup>> result;
};

// A faceted ball of radius 1, for the explosion's flash.
std::shared_ptr<const render::Mesh> makeBall() {
  std::vector<glm::vec3> points;
  constexpr int kPoints = 160;
  // Points spread evenly over the sphere, on a spiral.
  float golden = std::numbers::pi_v<float> * (3.0f - std::sqrt(5.0f));
  for (int i = 0; i < kPoints; ++i) {
    float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(kPoints);
    float ring = std::sqrt(1.0f - y * y);
    float angle = golden * static_cast<float>(i);
    points.push_back({ring * std::cos(angle), y, ring * std::sin(angle)});
  }
  auto mesh = std::make_shared<render::Mesh>();
  if (auto ball = geometry::convexHull(points)) geometry::addFlatFaces(*ball, *mesh);
  return mesh;
}

// A transform that stretches the unit cube into a beam from `from` to `to`.
glm::mat4 beamTransform(glm::vec3 from, glm::vec3 to, float thickness) {
  glm::vec3 along = to - from;
  float length = glm::length(along);
  glm::vec3 z = along / std::max(length, 1e-4f);
  glm::vec3 helper = std::abs(z.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
  glm::vec3 x = glm::normalize(glm::cross(helper, z));
  glm::vec3 y = glm::cross(z, x);
  glm::mat4 transform(1.0f);
  transform[0] = glm::vec4(x * thickness, 0.0f);
  transform[1] = glm::vec4(y * thickness, 0.0f);
  transform[2] = glm::vec4(z * length, 0.0f);
  transform[3] = glm::vec4((from + to) * 0.5f, 1.0f);
  return transform;
}

struct Beam {
  glm::vec3 from;
  glm::vec3 to;
  float age = 0.0f;
};

struct Flash {
  glm::vec3 position;
  glm::vec3 normal;
  float age = 0.0f;
};

// The last blast, as the debug view shows it, in the world as it was at the moment of the break.
struct BlastMarks {
  glm::vec3 hit;
  glm::vec3 center;
  float radius;
  std::vector<glm::vec3> points;
  int fragmentPoints;
};

// A steady color for a part, from where its corners are, so it keeps its color as long as it's
// whole. Muted and mid-bright, so neighbors differ in hue without any glaring.
glm::vec3 partColor(const geometry::Convex& part) {
  glm::vec3 sum(0.0f);
  for (glm::vec3 corner : part.corners) sum += corner;
  glm::ivec3 cell(glm::floor(sum * 37.0f));
  std::uint32_t h = static_cast<std::uint32_t>(cell.x) * 73856093u ^ static_cast<std::uint32_t>(cell.y) * 19349663u ^
                    static_cast<std::uint32_t>(cell.z) * 83492791u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  float hue = static_cast<float>(h % 360u) / 60.0f;
  glm::vec3 rgb = glm::clamp(glm::abs(glm::mod(hue + glm::vec3(0.0f, 4.0f, 2.0f), 6.0f) - 3.0f) - 1.0f, 0.0f, 1.0f);
  return glm::mix(glm::vec3(0.5f), rgb, 0.55f) * 0.55f;
}

class Asteroid final : public Island {
 public:
  void start(IslandContext& context) override {
    Tuning& tuning = context.tuning();
    tuning.bind("camera.move_speed", moveSpeed_);
    tuning.bind("camera.mouse_turn", mouseTurn_);
    tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
    tuning.bind("camera.key_turn_speed", keyTurnSpeed_);
    tuning.bind("rock.size", rockSize_);
    tuning.bind("rock.density", density_);
    tuning.bind("rock.color", rockColor_);
    tuning.bind("rock.smallest", smallest_);
    tuning.bind("rock.strength", strengthKJ_);
    tuning.bind("rock.grain", grain_);
    tuning.bind("rock.locked_energy", lockedEnergy_);
    tuning.bind("rock.test_cube", testCube_);
    tuning.bind("rock.seed", seed_);
    tuning.bind("view.show_breaking", showBreaking_);
    tuning.bind("blast.energy", energyMJ_);
    tuning.bind("blast.motion_share", motionShare_);
    tuning.bind("blast.flash_size", flashSize_);
    tuning.bind("blast.light_reach", lightReach_);
    tuning.bind("blast.light_brightness", lightBrightness_);
    tuning.bind("laser.color", laserColor_);
    tuning.bind("space.sun_color", sunColor_);
    tuning.bind("space.starlight", starlight_);
    tuning.bind("space.sun_size", sunSize_);
    tuning.bind("space.shadow_distance", shadowDistance_);

    Input& input = context.input();
    // Flying: forward, back and sideways as the camera faces, and straight up and down. Each binding
    // moves at a rate of 1 and update() scales it by the speed in tuning.
    move_ = input.addAxis2D("move", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
    rise_ = input.addAxis("rise", {KeyPair{Key::LeftShift, Key::Space, 1.0f},
                                   ButtonPair{ControllerButton::LeftShoulder, ControllerButton::RightShoulder, 1.0f}});
    // Turning the view: dragging with the right mouse button held, a stick, or the arrow keys.
    turnMouse_ = input.addAxis2D("turn_mouse", {MouseMotion{1.0f, MouseButton::Right}});
    turnStick_ = input.addAxis2D("turn_stick", {Stick{ControllerStick::Right, 1.0f}});
    turnKeys_ = input.addAxis2D("turn_keys", {KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}});
    fire_ = input.addButton("fire", {MouseButton::Left, ControllerTrigger::Right});
    reset_ = input.addButton("new_asteroid", {Key::R, ControllerButton::Start});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});

    DebugOptions& debug = context.debug();
    debug.slider("Laser energy (MJ)", energyMJ_, 0.1f, 20.0f, 0.1f);
    debug.slider("Rock strength (kJ per cubic meter)", strengthKJ_, 10.0f, 1000.0f, 10.0f);
    debug.slider("Share of energy into motion", motionShare_, 0.0f, 0.5f, 0.01f);
    debug.slider("Smallest piece (m)", smallest_, 0.1f, 2.0f, 0.05f);
    debug.slider("Asteroid size (m)", rockSize_, 2.0f, 40.0f, 0.5f);
    debug.slider("Flying speed (m/s)", moveSpeed_, 1.0f, 60.0f, 1.0f);
    debug.button("New asteroid", [this] { newRockRequested_ = true; });
    debug.toggle("Show how it breaks", showBreaking_);
    debug.toggle("A test cube instead of an asteroid", testCube_);

    // With a mouse, the cursor is the aim; a controller aims with a crosshair in the middle.
    context.setCursor(Cursor::Crosshair);
    hud_ = &context.ui().load(kHud);
    ball_ = makeBall();
    context.physics().setGravity(glm::vec3(0.0f));
    newRock(context.physics());
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    physics::World& world = context.physics();
    if (input.pressed(reset_) || std::exchange(newRockRequested_, false) || testCube_ != madeCube_ || seed_ != madeSeed_) newRock(world);
    // Headless, frames outrun the clock: a breakup is waited for, so it lands a step after the
    // shot, about when it would in play.
    if (!context.realTime()) {
      for (PendingBreak& pending : pendingBreaks_) pending.result.wait();
    }
    applyBreaks(world);

    // The mouse reports pixels moved; keys and sticks report how long they've been held, this frame.
    glm::vec2 turn = input.value(turnMouse_) * mouseTurn_ + input.value(turnStick_) * stickTurnSpeed_ +
                     input.value(turnKeys_) * keyTurnSpeed_;
    yaw_ -= turn.x;
    pitch_ = std::clamp(pitch_ + turn.y, -1.5f, 1.5f);

    glm::vec2 move = input.value(move_) * moveSpeed_;
    glm::vec3 forward = facing();
    glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
    eye_ += forward * move.y + right * move.x + glm::vec3(0.0f, 1.0f, 0.0f) * (input.value(rise_) * moveSpeed_);

    for (Beam& beam : beams_) beam.age += seconds;
    for (Flash& flash : flashes_) flash.age += seconds;
    std::erase_if(beams_, [](const Beam& beam) { return beam.age > kBeamSeconds; });
    std::erase_if(flashes_, [](const Flash& flash) { return flash.age > kFlashSeconds; });

    // While the right button turns the view the cursor is hidden; the aim stays where it was.
    bool controller = input.lastDevice() == Device::Controller;
    if (controller) {
      aim_ = glm::vec2(0.5f);
    } else if (std::optional<glm::vec2> pointer = input.pointer(); pointer && !input.held(fire_)) {
      aim_ = *pointer;
    }
    glm::vec2 size = context.windowSize();
    aspect_ = size.y > 0.0f ? size.x / size.y : aspect_;
    if (input.pressed(fire_)) fire(world);

    hud_->setClass("crosshair", "shown", controller);
    float largest = 0.0f;
    for (const auto& [id, piece] : pieces_) largest = std::max(largest, piece.mass);
    hud_->setText("count", std::format("{} {} · largest {}", pieces_.size(), pieces_.size() == 1 ? "piece" : "pieces", massText(largest)));
    hud_->setText("hint", controller ? kControllerHint : kKeyboardHint);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    physics::World& world = context.physics();
    scene.camera = camera();
    scene.sunDirection = glm::normalize(glm::vec3(-1.0f, 0.45f, 0.25f));
    scene.sunColor = sunColor_;
    scene.skyColor = glm::vec3(0.0f);
    // Showing how it breaks, the side away from the sun is lit too, so every part shows.
    scene.ambientAbove = scene.ambientBelow = showBreaking_ ? glm::vec3(0.28f, 0.29f, 0.32f) : starlight_;
    scene.hazeRange = 0.0f;
    scene.stars = true;
    scene.sunSize = glm::radians(sunSize_);
    scene.shadows = true;
    scene.shadowDistance = shadowDistance_;

    scene.models.reserve(pieces_.size() + flashes_.size());
    for (auto& [id, piece] : pieces_) {
      physics::Pose pose = world.pose(piece.body);
      glm::mat4 transform = glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation);
      if (!showBreaking_) {
        scene.models.push_back({piece.mesh, transform, rockColor_, render::Surface::Rock});
        continue;
      }
      // Under the hood: every convex part, plain, in a color of its own.
      if (piece.partMeshes.empty()) {
        for (const geometry::Convex& part : piece.parts) piece.partMeshes.push_back(meshOf({part}));
      }
      for (std::size_t i = 0; i < piece.parts.size(); ++i) {
        scene.models.push_back({piece.partMeshes[i], transform, partColor(piece.parts[i]), render::Surface::Plain});
      }
      for (const Flaw& flaw : piece.flaws) addFlawRing(scene, transform, flaw);
    }
    if (showBreaking_ && lastBlast_) addBlastMarks(scene, *lastBlast_);

    for (const Beam& beam : beams_) {
      float left = 1.0f - beam.age / kBeamSeconds;
      scene.boxes.push_back({beamTransform(beam.from, beam.to, 0.035f * left), laserColor_, render::Surface::Glowing});
    }
    for (const Flash& flash : flashes_) {
      float t = flash.age / kFlashSeconds;
      // Swells fast, then shrinks away, cooling from white-yellow to deep orange.
      float swell = std::min(flash.age / 0.06f, 1.0f);
      float radius = flashSize_ * swell * (1.0f - t) * (1.0f - t);
      glm::vec3 color = glm::mix(glm::vec3(1.0f, 0.95f, 0.75f), glm::vec3(1.0f, 0.35f, 0.08f), std::sqrt(t));
      glm::vec3 at = flash.position + flash.normal * radius * 0.3f;
      scene.models.push_back({ball_, glm::translate(glm::mat4(1.0f), at) * glm::scale(glm::mat4(1.0f), glm::vec3(radius)), color,
                              render::Surface::Glowing});
      float fade = (1.0f - t) * (1.0f - t);
      scene.lights.push_back({flash.position + flash.normal * flashSize_ * 0.8f, glm::vec3(1.0f, 0.7f, 0.4f) * lightBrightness_ * fade,
                              lightReach_});
    }
  }

 private:
  glm::vec3 facing() const {
    return {std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), std::cos(yaw_) * std::cos(pitch_)};
  }

  // The last blast: where the laser hit (white), the blast's center (yellow), a sphere of the blast
  // radius around it (yellow rings), the points that split off fragments (orange), and the ring of
  // points that keep the rest whole (blue). Rock is cut along the halfway planes between points.
  static void addBlastMarks(render::Scene& scene, const BlastMarks& marks) {
    auto dot = [&scene](glm::vec3 at, float size, glm::vec3 color) {
      scene.boxes.push_back({glm::translate(glm::mat4(1.0f), at) * glm::scale(glm::mat4(1.0f), glm::vec3(size)), color,
                             render::Surface::Glowing});
    };
    glm::vec3 yellow(1.0f, 0.85f, 0.2f);
    dot(marks.hit, 0.22f, glm::vec3(1.0f));
    dot(marks.center, 0.22f, yellow);
    for (std::size_t i = 0; i < marks.points.size(); ++i) {
      bool fragment = static_cast<int>(i) < marks.fragmentPoints;
      dot(marks.points[i], 0.14f, fragment ? glm::vec3(1.0f, 0.45f, 0.1f) : glm::vec3(0.25f, 0.6f, 1.0f));
    }
    constexpr int kSegments = 48;
    const glm::vec3 axes[3][2] = {{{1, 0, 0}, {0, 1, 0}}, {{0, 1, 0}, {0, 0, 1}}, {{0, 0, 1}, {1, 0, 0}}};
    for (const auto& axis : axes) {
      for (int i = 0; i < kSegments; ++i) {
        float a = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kSegments;
        float b = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i + 1) / kSegments;
        glm::vec3 from = marks.center + (axis[0] * std::cos(a) + axis[1] * std::sin(a)) * marks.radius;
        glm::vec3 to = marks.center + (axis[0] * std::cos(b) + axis[1] * std::sin(b)) * marks.radius;
        scene.boxes.push_back({beamTransform(from, to, 0.03f), yellow, render::Surface::Glowing});
      }
    }
  }

  Blast blast() const {
    return {.energy = energyMJ_ * 1.0e6f,
            .strength = strengthKJ_ * 1.0e3f,
            .motionShare = motionShare_,
            .smallest = smallest_,
            .grain = grain_,
            .lockedEnergy = lockedEnergy_};
  }

  // A flaw's edge, as the debug view shows it: a pink ring where the hidden crack ends.
  static void addFlawRing(render::Scene& scene, const glm::mat4& transform, const Flaw& flaw) {
    glm::vec3 helper = std::abs(flaw.normal.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 u = glm::normalize(glm::cross(helper, flaw.normal));
    glm::vec3 v = glm::cross(flaw.normal, u);
    auto at = [&](int i) {
      float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / 64.0f;
      glm::vec3 local = flaw.center + (u * std::cos(angle) + v * std::sin(angle)) * flaw.radius;
      return glm::vec3(transform * glm::vec4(local, 1.0f));
    };
    for (int i = 0; i < 64; ++i) {
      scene.boxes.push_back({beamTransform(at(i), at(i + 1), 0.05f), glm::vec3(1.0f, 0.3f, 0.65f), render::Surface::Glowing});
    }
  }

  render::Camera camera() const {
    render::Camera camera;
    camera.position = eye_;
    camera.target = eye_ + facing();
    camera.nearPlane = 0.2f;
    camera.farPlane = 2000.0f;
    return camera;
  }

  void newRock(physics::World& world) {
    // A breakup still being worked out belongs to the old asteroid; let it finish and drop it.
    for (PendingBreak& pending : pendingBreaks_) pending.result.wait();
    pendingBreaks_.clear();
    for (const auto& [id, piece] : pieces_) world.remove(piece.body);
    pieces_.clear();
    madeCube_ = testCube_;
    madeSeed_ = seed_;
    if (seed_ > 0.0f) random_.restart(static_cast<std::uint32_t>(seed_));
    Parts parts = testCube_ ? makeCube(rockSize_) : makeRock(random_, rockSize_);
    std::vector<Flaw> flaws = makeFlaws(random_, parts, rockSize_);
    std::optional<physics::Body> rock =
        addPiece(world, std::move(parts), std::move(flaws), physics::Pose{glm::vec3(0.0f), glm::identity<glm::quat>()});
    // The camera starts back at a distance, facing the new asteroid with the sun off to the left,
    // so it shows both its lit side and its shadowed one.
    glm::vec3 center = rock ? world.centerOfMass(*rock) : glm::vec3(0.0f);
    // The distance grows less than the asteroid does, so a bigger one looks bigger.
    eye_ = center + glm::normalize(glm::vec3(-0.55f, 0.25f, 1.0f)) * (rockSize_ * 1.3f + 22.0f);
    glm::vec3 toward = glm::normalize(center - eye_);
    yaw_ = std::atan2(toward.x, toward.z);
    pitch_ = std::asin(toward.y);
    beams_.clear();
    flashes_.clear();
    lastBlast_.reset();
  }

  // Makes a body of rock from parts in its own space, placed at `pose`.
  std::optional<physics::Body> addPiece(physics::World& world, Parts parts, std::vector<Flaw> flaws, const physics::Pose& pose) {
    std::vector<std::vector<glm::vec3>> corners;
    for (const geometry::Convex& part : parts) corners.push_back(part.corners);
    std::optional<physics::HullsShape> shape = physics::World::buildHulls(corners, density_);
    if (!shape) return std::nullopt;
    std::shared_ptr<const render::Mesh> mesh = meshOf(parts);
    return addPiece(world, Ready{std::move(parts), std::move(*shape), std::move(mesh), false, std::move(flaws)}, pose);
  }

  physics::Body addPiece(physics::World& world, Ready ready, const physics::Pose& pose) {
    physics::Body body = world.addHulls(ready.shape, {.position = pose.position,
                                                       .rotation = pose.rotation,
                                                       // Empty space: nothing slows the rock, and it never sleeps, however slowly it turns.
                                                       .behavior = {.linearDamping = 0.0f, .angularDamping = 0.0f, .canSleep = false}});
    pieces_.emplace(body.id, Piece{body, std::move(ready.parts), std::move(ready.mesh), world.mass(body), false, std::move(ready.flaws)});
    return body;
  }

  void fire(physics::World& world) {
    render::Camera view = camera();
    glm::vec3 forward = facing();
    glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
    glm::vec3 up = glm::cross(right, forward);
    glm::vec3 aim = view.directionThrough(aim_, aspect_);
    // The laser leaves from just below and right of the view, so its beam shows on the way in.
    glm::vec3 muzzle = eye_ + right * 1.2f - up * 0.8f + forward * 1.5f;

    std::optional<physics::RayHit> hit = world.castRay(eye_, eye_ + aim * kLaserReach);
    if (!hit) {
      beams_.push_back({muzzle, eye_ + aim * kLaserReach});
      return;
    }
    beams_.push_back({muzzle, hit->position});
    flashes_.push_back({hit->position, hit->normal});

    auto found = pieces_.find(hit->body.id);
    if (found == pieces_.end()) return;
    Piece& piece = found->second;
    // A piece too small to break is only thrown, as a fragment would be.
    if (sizeOf(piece.parts) < smallest_) {
      float speed = blast().speedAt(glm::length(world.centerOfMass(piece.body) - hit->position), density_);
      world.addImpulse(piece.body, -hit->normal * piece.mass * speed, hit->position);
      return;
    }
    if (piece.breaking) return;
    piece.breaking = true;
    // The breakup is worked out on another thread, in the piece's own space, so the frame never waits for it.
    physics::Pose pose = world.simulatedPose(piece.body);
    glm::quat back = glm::inverse(pose.rotation);
    glm::vec3 localHit = back * (hit->position - pose.position);
    glm::vec3 localNormal = back * hit->normal;
    Blast settings = blast();
    std::uint32_t seed = static_cast<std::uint32_t>(random_.between(0, 1 << 30));
    pendingBreaks_.push_back({piece.body.id, localHit, localNormal,
                              std::async(std::launch::async, [parts = piece.parts, flaws = piece.flaws, localHit, localNormal, settings,
                                                              seed, density = density_] {
                                return prepareBreak(parts, flaws, localHit, localNormal, settings, seed, density);
                              })});
  }

  // Swaps each piece whose breakup is ready for the pieces it broke into: each keeps moving as the
  // piece did, the fragments are thrown out from the blast, and what's left takes the push back.
  void applyBreaks(physics::World& world) {
    for (auto it = pendingBreaks_.begin(); it != pendingBreaks_.end();) {
      if (it->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        ++it;
        continue;
      }
      std::optional<ReadyBreakup> breakup = it->result.get();
      auto found = pieces_.find(it->body);
      if (found != pieces_.end()) {
        found->second.breaking = false;
        if (breakup) shatter(world, found->second, *breakup, it->hit, it->normal);
      }
      it = pendingBreaks_.erase(it);
    }
  }

  void shatter(physics::World& world, Piece& piece, ReadyBreakup& breakup, glm::vec3 hitPoint, glm::vec3 hitNormal) {
    physics::Body old = piece.body;
    physics::Pose pose = world.simulatedPose(old);
    glm::vec3 oldCenter = world.centerOfMass(old);
    glm::vec3 velocity = world.linearVelocity(old);
    glm::vec3 spin = world.angularVelocity(old);
    glm::vec3 blastCenter = pose.position + pose.rotation * breakup.center;
    BlastMarks marks{pose.position + pose.rotation * hitPoint, blastCenter, blast().radius(), {}, breakup.fragmentPoints};
    for (glm::vec3 point : breakup.points) marks.points.push_back(pose.position + pose.rotation * point);
    lastBlast_ = std::move(marks);
    world.remove(old);
    pieces_.erase(old.id);

    glm::vec3 thrown(0.0f);  // the momentum given to the fragments
    std::optional<physics::Body> biggestLeft;
    float biggestMass = 0.0f;
    std::unordered_map<std::size_t, physics::Body> bodyOfGroup;
    for (Ready& group : breakup.pieces) {
      std::size_t groupIndex = group.group;
      // The corner nearest the blast, where its push lands.
      glm::vec3 nearest(0.0f);
      float nearestDistance = std::numeric_limits<float>::max();
      for (const geometry::Convex& part : group.parts) {
        for (glm::vec3 corner : part.corners) {
          glm::vec3 at = pose.position + pose.rotation * corner;
          float distance = glm::length(at - blastCenter);
          if (distance < nearestDistance) {
            nearestDistance = distance;
            nearest = at;
          }
        }
      }
      bool fragment = group.fragment;
      std::optional<physics::Body> body = addPiece(world, std::move(group), pose);
      bodyOfGroup.emplace(groupIndex, *body);
      // Every piece carries on as that part of the old one was moving, spin included.
      glm::vec3 center = world.centerOfMass(*body);
      world.setVelocity(*body, velocity + glm::cross(spin, center - oldCenter), spin);
      float mass = pieces_.at(body->id).mass;
      if (fragment) {
        // Thrown away from the blast's center, as fast as the energy where it was sends it, and out
        // of the crater: the blast escapes the way the surface faced, so nothing is driven into the
        // rock. Pushed where it faces the blast, so it spins as it goes.
        glm::vec3 outward = pose.rotation * hitNormal;
        glm::vec3 away = center - blastCenter;
        float distance = glm::length(away);
        glm::vec3 spread = distance > 1e-4f ? away / distance : outward;
        spread -= std::min(glm::dot(spread, outward), 0.0f) * outward;  // never back into the rock
        glm::vec3 direction = glm::normalize(spread + outward);
        float speed = blast().speedAt(distance, density_);
        glm::vec3 impulse = direction * mass * speed;
        world.addImpulse(*body, impulse, nearest);
        thrown += impulse;
      } else if (mass > biggestMass) {
        biggestMass = mass;
        biggestLeft = body;
      }
    }
    // What's left takes the push back: the momentum thrown out, in the opposite direction.
    if (biggestLeft) world.addImpulse(*biggestLeft, -thrown, blastCenter);

    // Where a flaw gave way, the stress the rock held there lets go and springs the two sides
    // apart: equal and opposite pushes, whose motion carries the energy let go.
    for (const Breakup::Crack& crack : breakup.cracks) {
      glm::vec3 across = pose.rotation * crack.flaw.normal;
      auto massOf = [&](const std::vector<std::size_t>& groups) {
        float mass = 0.0f;
        for (std::size_t g : groups) {
          if (auto found = bodyOfGroup.find(g); found != bodyOfGroup.end()) mass += pieces_.at(found->second.id).mass;
        }
        return mass;
      };
      float above = massOf(crack.above);
      float below = massOf(crack.below);
      if (above <= 0.0f || below <= 0.0f) continue;
      // Two masses pushed apart with momentum p carry p^2/2 (1/above + 1/below) of energy.
      float push = std::sqrt(2.0f * crack.energy / (1.0f / above + 1.0f / below));
      auto spring = [&](const std::vector<std::size_t>& groups, float side, float sideMass) {
        for (std::size_t g : groups) {
          auto found = bodyOfGroup.find(g);
          if (found == bodyOfGroup.end()) continue;
          float share = pieces_.at(found->second.id).mass / sideMass;
          world.addImpulse(found->second, across * side * push * share, world.centerOfMass(found->second));
        }
      };
      spring(crack.above, 1.0f, above);
      spring(crack.below, -1.0f, below);
    }
  }

  // Tuning: defaults, until tuning.toml says otherwise.
  float moveSpeed_ = 20.0f;
  float mouseTurn_ = 0.004f;
  float stickTurnSpeed_ = 2.0f;
  float keyTurnSpeed_ = 1.5f;
  float rockSize_ = 18.0f;
  float density_ = 2500.0f;
  glm::vec3 rockColor_{0.2f, 0.18f, 0.16f};
  float energyMJ_ = 1.2f;      // the laser's blast, in millions of joules
  float strengthKJ_ = 100.0f;  // thousands of joules to break a cubic meter of the rock
  float motionShare_ = 0.05f;
  float smallest_ = 0.35f;
  float grain_ = 0.1f;           // meters
  float lockedEnergy_ = 500.0f;  // joules a square meter of crack
  float flashSize_ = 1.6f;
  float lightReach_ = 14.0f;
  float lightBrightness_ = 6.0f;
  glm::vec3 laserColor_{1.0f, 0.35f, 0.25f};
  glm::vec3 sunColor_{1.9f, 1.8f, 1.65f};
  glm::vec3 starlight_{0.018f, 0.02f, 0.026f};
  float sunSize_ = 2.5f;          // degrees, from the sun's middle to its edge
  float shadowDistance_ = 60.0f;  // meters from the camera that shadows reach

  ButtonAction fire_{}, reset_{}, quit_{};
  AxisAction rise_{};
  Axis2DAction move_{}, turnMouse_{}, turnStick_{}, turnKeys_{};
  ui::Document* hud_ = nullptr;

  Random random_;
  std::unordered_map<std::uint32_t, Piece> pieces_;
  std::vector<PendingBreak> pendingBreaks_;
  std::shared_ptr<const render::Mesh> ball_;
  glm::vec3 eye_{0.0f};
  float yaw_ = 0.0f;
  float pitch_ = 0.0f;
  glm::vec2 aim_{0.5f};
  float aspect_ = 16.0f / 9.0f;
  bool newRockRequested_ = false;
  std::vector<Beam> beams_;
  std::vector<Flash> flashes_;
  bool showBreaking_ = false;
  bool testCube_ = false;
  float seed_ = 0.0f;  // above zero, every new rock and every break comes out the same, for comparing
  bool madeCube_ = false;  // whether the rock there now is the test cube, and its seed
  float madeSeed_ = 0.0f;
  std::optional<BlastMarks> lastBlast_;
};

}  // namespace
}  // namespace archipelago::asteroid

ARCHIPELAGO_ISLAND(asteroid, "Asteroid", Demo, archipelago::asteroid::Asteroid)
