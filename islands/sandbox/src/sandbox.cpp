// A playground for trying the engine out: a pyramid of boxes, a box thrown into it, and
// more boxes to drop on demand.

#include <archipelago/engine/island.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace archipelago::sandbox {
namespace {

using namespace input;

// Linear RGB.
constexpr glm::vec3 kPalette[] = {
    {0.80f, 0.22f, 0.08f}, {0.90f, 0.55f, 0.10f}, {0.12f, 0.35f, 0.70f},
    {0.15f, 0.50f, 0.25f}, {0.55f, 0.18f, 0.45f}, {0.85f, 0.82f, 0.75f},
};

constexpr int kPyramidBase = 7;
constexpr float kBoxSize = 1.0f;
constexpr float kGap = 0.02f;
constexpr glm::vec3 kTarget{0.0f, 2.5f, 0.0f};

// The same small pseudo-random sequence every run, so runs are repeatable.
class Random {
 public:
  float next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return static_cast<float>(state_ & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
  }
  float between(float low, float high) { return low + (high - low) * next(); }

 private:
  std::uint32_t state_ = 0x9E3779B9u;
};

enum class Role : std::uint8_t { Floor, Stacked, Thrown, Dropped };

struct Box {
  physics::Body body;
  glm::vec3 size;
  Role role;
  int colorIndex;
};

class Sandbox final : public Island {
 public:
  void start(IslandContext& context) override {
    Tuning& tuning = context.tuning();
    tuning.bind("camera.turn_speed", turnSpeed_);
    tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
    tuning.bind("camera.mouse_turn", mouseTurn_);
    tuning.bind("camera.zoom_speed", zoomSpeed_);
    tuning.bind("world.floor_color", floorColor_);
    tuning.bind("world.thrown_color", thrownColor_);

    Input& input = context.input();
    // Looking right or up turns the view that way: from the mouse (while the right button is
    // held), WASD or the arrow keys, or either stick. Each has its own speed in tuning, so the
    // actions are bound at a rate of 1 and scaled in update().
    lookMouse_ = input.addAxis2D("look_mouse", {MouseMotion{1.0f, MouseButton::Right}});
    lookKeys_ = input.addAxis2D("look_keys", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f},
                                              KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}});
    lookStick_ = input.addAxis2D("look_stick", {Stick{ControllerStick::Right, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
    // Positive zooms out.
    zoom_ = input.addAxis("zoom", {
                                      MouseWheel{-0.1f},
                                      KeyPair{Key::E, Key::Q, 1.0f},
                                      TriggerPair{ControllerTrigger::Right, ControllerTrigger::Left, 1.0f},
                                  });
    drop_ = input.addButton("drop_box", {Key::Space, MouseButton::Left, ControllerButton::South});
    reset_ = input.addButton("reset", {Key::R, ControllerButton::North});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});

    DebugOptions& debug = context.debug();
    debug.slider("Gravity", gravity_, 0.0f, 30.0f, 0.5f);
    debug.button("Drop a box", [this] { dropRequested_ = true; });
    debug.button("Rebuild the pyramid", [this] { rebuildRequested_ = true; });

    build(context.physics());
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    if (input.pressed(reset_) || std::exchange(rebuildRequested_, false)) {
      for (const Box& box : boxes_) context.physics().remove(box.body);
      boxes_.clear();
      build(context.physics());
    }
    if (input.pressed(drop_) || std::exchange(dropRequested_, false)) dropBox(context.physics());
    context.physics().setGravity({0.0f, -gravity_, 0.0f});

    // The mouse reports pixels moved; keys and sticks report how long they've been held, this frame.
    (void)seconds;
    glm::vec2 turn = input.value(lookMouse_) * mouseTurn_ + input.value(lookKeys_) * turnSpeed_ +
                     input.value(lookStick_) * stickTurnSpeed_;
    // The camera circles the target, so looking right moves it left and looking up moves it down.
    yaw_ -= turn.x;
    pitch_ = std::clamp(pitch_ - turn.y, 0.05f, 1.45f);
    distance_ = std::clamp(distance_ + input.value(zoom_) * zoomSpeed_, 5.0f, 70.0f);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    scene.camera.target = kTarget;
    scene.camera.position = kTarget + distance_ * glm::vec3(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_),
                                                             std::cos(yaw_) * std::cos(pitch_));
    scene.boxes.reserve(boxes_.size());
    for (const Box& box : boxes_) {
      physics::Pose pose = context.physics().pose(box.body);
      glm::mat4 transform = glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation) *
                            glm::scale(glm::mat4(1.0f), box.size);
      scene.boxes.push_back({transform, colorOf(box), box.role == Role::Floor ? render::Surface::Checkered : render::Surface::Plain});
    }
  }

 private:
  glm::vec3 colorOf(const Box& box) const {
    switch (box.role) {
      case Role::Floor: return floorColor_;
      case Role::Thrown: return thrownColor_;
      default: return kPalette[box.colorIndex % 6];
    }
  }

  void add(physics::World& world, const physics::BoxDesc& desc, Role role, int colorIndex = 0) {
    boxes_.push_back({world.addBox(desc), desc.halfExtents * 2.0f, role, colorIndex});
  }

  void build(physics::World& world) {
    random_ = Random();
    add(world, {.halfExtents = {200.0f, 0.5f, 200.0f}, .position = {0.0f, -0.5f, 0.0f}, .motion = physics::Motion::Static},
        Role::Floor);

    int colorIndex = 0;
    for (int row = 0; row < kPyramidBase; ++row) {
      int count = kPyramidBase - row;
      for (int i = 0; i < count; ++i) {
        float x = (static_cast<float>(i) - static_cast<float>(count - 1) / 2.0f) * (kBoxSize + kGap);
        float y = kBoxSize / 2.0f + static_cast<float>(row) * (kBoxSize + kGap);
        add(world, {.halfExtents = glm::vec3(kBoxSize / 2.0f), .position = {x, y, 0.0f}}, Role::Stacked, colorIndex++);
      }
    }

    // A heavy box thrown at the pyramid, arriving a little under a second in.
    add(world,
        {.halfExtents = glm::vec3(0.8f),
         .position = {-12.0f, 3.0f, 0.3f},
         .rotation = glm::angleAxis(0.4f, glm::normalize(glm::vec3(1.0f, 1.0f, 0.0f))),
         .linearVelocity = {11.0f, 4.0f, 0.0f},
         .angularVelocity = {0.0f, 2.0f, 3.0f}},
        Role::Thrown);
  }

  void dropBox(physics::World& world) {
    glm::vec3 half(random_.between(0.3f, 0.7f), random_.between(0.3f, 0.7f), random_.between(0.3f, 0.7f));
    glm::vec3 position(random_.between(-2.0f, 2.0f), 12.0f, random_.between(-2.0f, 2.0f));
    glm::vec3 axis = glm::normalize(glm::vec3(random_.between(-1.0f, 1.0f), 1.0f, random_.between(-1.0f, 1.0f)));
    add(world, {.halfExtents = half, .position = position, .rotation = glm::angleAxis(random_.between(0.0f, 3.0f), axis)},
        Role::Dropped, dropped_++);
  }

  // Tuning: defaults, until tuning.toml says otherwise.
  float turnSpeed_ = 1.8f;
  float stickTurnSpeed_ = 2.4f;
  float mouseTurn_ = 0.005f;
  float zoomSpeed_ = 14.0f;
  glm::vec3 floorColor_{0.42f, 0.42f, 0.40f};
  glm::vec3 thrownColor_{0.85f, 0.08f, 0.06f};

  ButtonAction drop_{}, reset_{}, quit_{};
  AxisAction zoom_{};
  Axis2DAction lookMouse_{}, lookKeys_{}, lookStick_{};
  float yaw_ = 0.55f;
  float pitch_ = 0.32f;
  float distance_ = 20.0f;
  float gravity_ = 9.81f;
  bool dropRequested_ = false;
  bool rebuildRequested_ = false;
  std::vector<Box> boxes_;
  Random random_;
  int dropped_ = 0;
};

}  // namespace
}  // namespace archipelago::sandbox

ARCHIPELAGO_ISLAND(sandbox, "Sandbox", Demo, archipelago::sandbox::Sandbox)
