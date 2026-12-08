// A tech demo of destructible environments: an asteroid in empty space, to orbit and shoot with
// explosive lasers.

#include <archipelago/engine/island.hpp>
#include <archipelago/geometry/convex.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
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
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; font-size: 13dp; color: #8893a0; }
</style></head><body>
<div id="crosshair"><div class="bar" id="left"></div><div class="bar" id="right"></div><div class="bar" id="up"></div><div class="bar" id="down"></div></div>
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

// The rock as the physics and the drawing both see it: convex parts, overlapping into one lumpy
// shape, so its surface has hollows and ridges.
struct RockShape {
  std::vector<std::vector<glm::vec3>> parts;  // each part's corners
  std::shared_ptr<const render::Mesh> mesh;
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

RockShape makeRock(Random& random, float size) {
  glm::vec3 radii = size * glm::vec3(random.between(1.0f, 1.3f), random.between(0.75f, 1.0f), random.between(0.6f, 0.85f));
  glm::quat turn = random.rotation();

  std::vector<geometry::Convex> lumps;
  if (auto body = lump(random, glm::vec3(0.0f), radii * 0.92f, turn, 90, 0.2f)) lumps.push_back(std::move(*body));
  // Many smaller, angular lumps just under and over the surface, for ridges and hollows.
  int count = random.between(14, 22);
  for (int i = 0; i < count; ++i) {
    glm::vec3 center = turn * (random.direction() * radii * random.between(0.6f, 0.85f));
    glm::vec3 lumpRadii = size * random.between(0.22f, 0.42f) *
                          glm::vec3(random.between(0.7f, 1.3f), random.between(0.7f, 1.3f), random.between(0.5f, 1.0f));
    if (auto extra = lump(random, center, lumpRadii, random.rotation(), 22, 0.35f)) lumps.push_back(std::move(*extra));
  }

  RockShape rock;
  auto mesh = std::make_shared<render::Mesh>();
  for (const geometry::Convex& convex : lumps) {
    rock.parts.push_back(convex.corners);
    geometry::addFlatFaces(convex, *mesh);
  }
  rock.mesh = std::move(mesh);
  return rock;
}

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
    tuning.bind("blast.impulse", blastImpulse_);
    tuning.bind("blast.flash_size", flashSize_);
    tuning.bind("blast.light_reach", lightReach_);
    tuning.bind("blast.light_brightness", lightBrightness_);
    tuning.bind("laser.color", laserColor_);
    tuning.bind("space.sun_color", sunColor_);
    tuning.bind("space.starlight", starlight_);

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
    debug.slider("Blast impulse (MN·s)", blastImpulse_, 0.0f, 2.0f, 0.02f);
    debug.slider("Asteroid size (m)", rockSize_, 2.0f, 20.0f, 0.5f);
    debug.slider("Flying speed (m/s)", moveSpeed_, 1.0f, 60.0f, 1.0f);
    debug.button("New asteroid", [this] { newRockRequested_ = true; });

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
    if (input.pressed(reset_) || std::exchange(newRockRequested_, false)) newRock(world);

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
    hud_->setText("hint", controller ? kControllerHint : kKeyboardHint);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    physics::World& world = context.physics();
    scene.camera = camera();
    scene.sunDirection = glm::normalize(glm::vec3(-0.6f, 0.35f, 0.7f));
    scene.sunColor = sunColor_;
    scene.skyColor = glm::vec3(0.0f);
    scene.ambientAbove = scene.ambientBelow = starlight_;
    scene.hazeRange = 0.0f;
    scene.stars = true;

    physics::Pose pose = world.pose(rock_);
    glm::mat4 rockTransform = glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation);
    scene.models.push_back({rockMesh_, rockTransform, rockColor_, render::Surface::Plain});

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

  render::Camera camera() const {
    render::Camera camera;
    camera.position = eye_;
    camera.target = eye_ + facing();
    camera.nearPlane = 0.2f;
    camera.farPlane = 2000.0f;
    return camera;
  }

  void newRock(physics::World& world) {
    if (rockMade_) world.remove(rock_);
    RockShape shape = makeRock(random_, rockSize_);
    rock_ = world.addHulls({.parts = std::move(shape.parts),
                            // Empty space: nothing slows the rock, and it never sleeps, however slowly it turns.
                            .behavior = {.linearDamping = 0.0f, .angularDamping = 0.0f, .canSleep = false, .density = density_}});
    rockMesh_ = std::move(shape.mesh);
    rockMade_ = true;
    // The camera starts back at a distance, facing the new asteroid.
    eye_ = world.centerOfMass(rock_) + glm::vec3(0.4f, 0.25f, 1.0f) * rockSize_ * 3.4f;
    glm::vec3 toward = glm::normalize(world.centerOfMass(rock_) - eye_);
    yaw_ = std::atan2(toward.x, toward.z);
    pitch_ = std::asin(toward.y);
    beams_.clear();
    flashes_.clear();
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
    // The blast pushes on the surface where it hits, straight into the rock.
    world.addImpulse(hit->body, -hit->normal * blastImpulse_ * 1.0e6f, hit->position);
  }

  // Tuning: defaults, until tuning.toml says otherwise.
  float moveSpeed_ = 12.0f;
  float mouseTurn_ = 0.004f;
  float stickTurnSpeed_ = 2.0f;
  float keyTurnSpeed_ = 1.5f;
  float rockSize_ = 6.0f;
  float density_ = 2500.0f;
  glm::vec3 rockColor_{0.2f, 0.18f, 0.16f};
  float blastImpulse_ = 0.1f;  // millions of newton-seconds
  float flashSize_ = 1.6f;
  float lightReach_ = 14.0f;
  float lightBrightness_ = 6.0f;
  glm::vec3 laserColor_{1.0f, 0.35f, 0.25f};
  glm::vec3 sunColor_{1.9f, 1.8f, 1.65f};
  glm::vec3 starlight_{0.018f, 0.02f, 0.026f};

  ButtonAction fire_{}, reset_{}, quit_{};
  AxisAction rise_{};
  Axis2DAction move_{}, turnMouse_{}, turnStick_{}, turnKeys_{};
  ui::Document* hud_ = nullptr;

  Random random_;
  physics::Body rock_{};
  bool rockMade_ = false;
  std::shared_ptr<const render::Mesh> rockMesh_;
  std::shared_ptr<const render::Mesh> ball_;
  glm::vec3 eye_{0.0f};
  float yaw_ = 0.0f;
  float pitch_ = 0.0f;
  glm::vec2 aim_{0.5f};
  float aspect_ = 16.0f / 9.0f;
  bool newRockRequested_ = false;
  std::vector<Beam> beams_;
  std::vector<Flash> flashes_;
};

}  // namespace
}  // namespace archipelago::asteroid

ARCHIPELAGO_ISLAND(asteroid, "Asteroid", Demo, archipelago::asteroid::Asteroid)
