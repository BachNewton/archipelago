// A throwaway playground for trying the engine: a pyramid of boxes, a box thrown into it, and
// more boxes to drop on demand.

#include <archipelago/engine/game.hpp>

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
constexpr glm::vec3 kFloorColor{0.42f, 0.42f, 0.40f};
constexpr glm::vec3 kThrownColor{0.85f, 0.08f, 0.06f};

constexpr int kPyramidBase = 7;
constexpr float kBoxSize = 1.0f;
constexpr float kGap = 0.02f;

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

struct Box {
  physics::Body body;
  glm::vec3 size;
  glm::vec3 color;
  render::Surface surface = render::Surface::Plain;
};

class Sandbox final : public Game {
 public:
  void start(GameContext& context) override {
    Input& input = context.input();
    // Looking right or up turns the view that way, from the mouse (while the right button is
    // held), WASD, the arrow keys, or either stick.
    look_ = input.addAxis2D("look", {
                                        MouseMotion{0.005f, MouseButton::Right},
                                        KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.8f},
                                        KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.8f},
                                        Stick{ControllerStick::Right, 2.4f},
                                        Stick{ControllerStick::Left, 2.4f},
                                    });
    // Positive zooms out.
    zoom_ = input.addAxis("zoom", {
                                      MouseWheel{-1.5f},
                                      KeyPair{Key::E, Key::Q, 14.0f},
                                      TriggerPair{ControllerTrigger::Right, ControllerTrigger::Left, 14.0f},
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

  void update(GameContext& context, float seconds) override {
    (void)seconds;  // every action already reports how far it moved this frame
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

    glm::vec2 look = input.value(look_);
    // The camera circles the target, so looking right moves it left and looking up moves it down.
    yaw_ -= look.x;
    pitch_ = std::clamp(pitch_ - look.y, 0.05f, 1.45f);
    distance_ = std::clamp(distance_ + input.value(zoom_), 5.0f, 70.0f);
  }

  void draw(GameContext& context, render::Scene& scene) override {
    scene.camera.target = kTarget;
    scene.camera.position = kTarget + distance_ * glm::vec3(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_),
                                                             std::cos(yaw_) * std::cos(pitch_));
    scene.boxes.reserve(boxes_.size());
    for (const Box& box : boxes_) {
      physics::Pose pose = context.physics().pose(box.body);
      glm::mat4 transform = glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation) *
                            glm::scale(glm::mat4(1.0f), box.size);
      scene.boxes.push_back({transform, box.color, box.surface});
    }
  }

 private:
  static constexpr glm::vec3 kTarget{0.0f, 2.5f, 0.0f};

  void add(physics::World& world, const physics::BoxDesc& desc, glm::vec3 color,
           render::Surface surface = render::Surface::Plain) {
    boxes_.push_back({world.addBox(desc), desc.halfExtents * 2.0f, color, surface});
  }

  void build(physics::World& world) {
    random_ = Random();
    add(world, {.halfExtents = {200.0f, 0.5f, 200.0f}, .position = {0.0f, -0.5f, 0.0f}, .motion = physics::Motion::Static},
        kFloorColor, render::Surface::Checkered);

    int colorIndex = 0;
    for (int row = 0; row < kPyramidBase; ++row) {
      int count = kPyramidBase - row;
      for (int i = 0; i < count; ++i) {
        float x = (static_cast<float>(i) - static_cast<float>(count - 1) / 2.0f) * (kBoxSize + kGap);
        float y = kBoxSize / 2.0f + static_cast<float>(row) * (kBoxSize + kGap);
        add(world, {.halfExtents = glm::vec3(kBoxSize / 2.0f), .position = {x, y, 0.0f}}, kPalette[colorIndex++ % 6]);
      }
    }

    // A heavy box thrown at the pyramid, arriving a little under a second in.
    add(world,
        {.halfExtents = glm::vec3(0.8f),
         .position = {-12.0f, 3.0f, 0.3f},
         .rotation = glm::angleAxis(0.4f, glm::normalize(glm::vec3(1.0f, 1.0f, 0.0f))),
         .linearVelocity = {11.0f, 4.0f, 0.0f},
         .angularVelocity = {0.0f, 2.0f, 3.0f}},
        kThrownColor);
  }

  void dropBox(physics::World& world) {
    glm::vec3 half(random_.between(0.3f, 0.7f), random_.between(0.3f, 0.7f), random_.between(0.3f, 0.7f));
    glm::vec3 position(random_.between(-2.0f, 2.0f), 12.0f, random_.between(-2.0f, 2.0f));
    glm::vec3 axis = glm::normalize(glm::vec3(random_.between(-1.0f, 1.0f), 1.0f, random_.between(-1.0f, 1.0f)));
    add(world, {.halfExtents = half, .position = position, .rotation = glm::angleAxis(random_.between(0.0f, 3.0f), axis)},
        kPalette[dropped_++ % 6]);
  }

  ButtonAction drop_{}, reset_{}, quit_{};
  AxisAction zoom_{};
  Axis2DAction look_{};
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

namespace archipelago::projects {

Project sandbox() {
  return {{"sandbox", "Sandbox"}, [] { return std::unique_ptr<Game>(new sandbox::Sandbox()); }};
}

}  // namespace archipelago::projects
