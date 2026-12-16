#include <archipelago/kits/look_camera.hpp>

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace archipelago::kits {

using namespace input;

void LookCamera::start(IslandContext& context, Settings settings) {
  settings_ = settings;
  Tuning& tuning = context.tuning();
  tuning.bind("camera.mouse_turn", mouseTurn_);
  tuning.bind("camera.key_turn_speed", keyTurnSpeed_);
  tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);

  // Each way of turning has its own speed in tuning, so the actions are bound at a rate of 1 and
  // scaled in update().
  Input& input = context.input();
  turnMouse_ = input.addAxis2D("turn_mouse", {MouseMotion{1.0f, MouseButton::Right}});
  std::vector<Axis2DBinding> keys{KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}};
  std::vector<Axis2DBinding> sticks{Stick{ControllerStick::Right, 1.0f}};
  if (settings.turnWithMoveKeys) {
    keys.push_back(KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f});
    sticks.push_back(Stick{ControllerStick::Left, 1.0f});
  }
  turnKeys_ = input.addAxis2D("turn_keys", keys);
  turnStick_ = input.addAxis2D("turn_stick", sticks);
}

void LookCamera::update(IslandContext& context) {
  Input& input = context.input();
  // The mouse reports pixels moved; keys and sticks report how long they've been held, this frame.
  glm::vec2 turn = input.value(turnMouse_) * mouseTurn_ + input.value(turnKeys_) * keyTurnSpeed_ +
                   input.value(turnStick_) * stickTurnSpeed_;
  settings_.yaw -= turn.x;
  settings_.pitch = std::clamp(settings_.pitch + turn.y, settings_.minPitch, settings_.maxPitch);
}

void LookCamera::place(render::Camera& camera, glm::vec3 eye) const {
  camera.position = eye;
  // The point it looks at is far along its facing: the renderer finds the direction from the eye
  // to it, and a point a meter off would be rounded to the eye's own precision, a thousandth of a
  // meter at 10 km up, stepping the view a pixel or more when narrowed.
  constexpr float kTargetDistance = 1.0e6f;
  camera.target = eye + facing() * kTargetDistance;
}

glm::vec3 LookCamera::facing() const {
  float yaw = settings_.yaw, pitch = settings_.pitch;
  return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
}

void LookCamera::face(glm::vec3 direction) {
  glm::vec3 toward = glm::normalize(direction);
  settings_.yaw = std::atan2(toward.x, toward.z);
  // Normalizing can leave y a hair past 1 for a direction straight up or down.
  settings_.pitch = std::clamp(std::asin(std::clamp(toward.y, -1.0f, 1.0f)), settings_.minPitch, settings_.maxPitch);
}

}  // namespace archipelago::kits
