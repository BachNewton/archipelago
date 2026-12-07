// A spiral of dominoes, tipped over by pushing the first one.

#include <archipelago/engine/island.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <vector>

namespace archipelago::dominoes {
namespace {

using namespace input;

constexpr glm::vec3 kHalfExtents{0.06f, 0.45f, 0.22f};  // thin, tall and wide
constexpr int kCount = 160;
constexpr float kSpacing = 0.55f;  // along the spiral, between dominoes

struct Domino {
  physics::Body body;
  glm::vec3 color;
};

class Dominoes final : public Island {
 public:
  void start(IslandContext& context) override {
    context.tuning().bind("dominoes.push", push_);
    context.tuning().bind("dominoes.spin_speed", spinSpeed_);
    context.tuning().bind("dominoes.push_at_start", pushAtStart_);

    Input& input = context.input();
    pushButton_ = input.addButton("push", {Key::Space, MouseButton::Left, ControllerButton::South});
    reset_ = input.addButton("reset", {Key::R, ControllerButton::North});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});

    context.debug().button("Set the dominoes up again", [this] { resetRequested_ = true; });
    build(context.physics());
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    if (input.pressed(reset_) || resetRequested_) {
      resetRequested_ = false;
      for (const Domino& domino : dominoes_) context.physics().remove(domino.body);
      context.physics().remove(floor_);
      dominoes_.clear();
      build(context.physics());
    }
    if ((input.pressed(pushButton_) || pushAtStart_) && !pushed_) {
      pushed_ = true;
      // Topple the first domino by replacing it with one already falling forward.
      physics::Pose first = context.physics().pose(dominoes_.front().body);
      context.physics().remove(dominoes_.front().body);
      glm::vec3 forward = first.rotation * glm::vec3(1.0f, 0.0f, 0.0f);
      dominoes_.front().body = context.physics().addBox({.halfExtents = kHalfExtents,
                                                         .position = first.position,
                                                         .rotation = first.rotation,
                                                         .linearVelocity = forward * push_,
                                                         .angularVelocity = glm::cross(glm::vec3(0, 1, 0), forward) * push_ * 2.0f});
    }
    angle_ += spinSpeed_ * seconds;
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    scene.camera.target = {0.0f, 0.0f, 0.0f};
    scene.camera.position = {std::sin(angle_) * 16.0f, 11.0f, std::cos(angle_) * 16.0f};
    scene.boxes.push_back({glm::translate(glm::mat4(1.0f), {0.0f, -0.5f, 0.0f}) * glm::scale(glm::mat4(1.0f), {400.0f, 1.0f, 400.0f}),
                           {0.30f, 0.36f, 0.42f}, render::Surface::Checkered});
    for (const Domino& domino : dominoes_) {
      physics::Pose pose = context.physics().pose(domino.body);
      scene.boxes.push_back({glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation) *
                                 glm::scale(glm::mat4(1.0f), kHalfExtents * 2.0f),
                             domino.color});
    }
  }

 private:
  // Dominoes along a spiral from the middle outwards, each facing the next.
  void build(physics::World& world) {
    pushed_ = false;
    floor_ = world.addBox({.halfExtents = {200.0f, 0.5f, 200.0f}, .position = {0.0f, -0.5f, 0.0f}, .motion = physics::Motion::Static});
    float theta = 4.0f;
    for (int i = 0; i < kCount; ++i) {
      float radius = 0.45f * theta;
      glm::vec3 position(radius * std::cos(theta), kHalfExtents.y, radius * std::sin(theta));
      // The direction of travel along the spiral, for the domino's face to point along.
      glm::vec3 tangent = glm::normalize(glm::vec3(0.45f * std::cos(theta) - radius * std::sin(theta), 0.0f,
                                                   0.45f * std::sin(theta) + radius * std::cos(theta)));
      glm::quat rotation = glm::angleAxis(std::atan2(-tangent.z, tangent.x), glm::vec3(0, 1, 0));
      float hue = static_cast<float>(i) / kCount;
      glm::vec3 color(0.5f + 0.45f * std::cos(6.28f * hue), 0.5f + 0.45f * std::cos(6.28f * (hue - 0.33f)),
                      0.5f + 0.45f * std::cos(6.28f * (hue - 0.67f)));
      dominoes_.push_back({world.addBox({.halfExtents = kHalfExtents, .position = position, .rotation = rotation}), color * color});
      theta += kSpacing / std::sqrt(radius * radius + 0.45f * 0.45f);
    }
  }

  float push_ = 1.2f;
  float spinSpeed_ = 0.15f;
  bool pushAtStart_ = false;
  ButtonAction pushButton_{}, reset_{}, quit_{};
  physics::Body floor_{};
  std::vector<Domino> dominoes_;
  bool pushed_ = false;
  bool resetRequested_ = false;
  float angle_ = 0.0f;
};

}  // namespace
}  // namespace archipelago::dominoes

ARCHIPELAGO_ISLAND(dominoes, "Dominoes", Demo, archipelago::dominoes::Dominoes)
