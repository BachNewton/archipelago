#include <archipelago/kits/fly_camera.hpp>

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace archipelago::kits {

using namespace input;

void FlyCamera::start(IslandContext& context, Settings settings) {
  look_.start(context, {.yaw = settings.yaw, .pitch = settings.pitch, .minPitch = -1.55f, .maxPitch = 1.55f});
  position_ = settings.position;
  Tuning& tuning = context.tuning();
  tuning.bind("camera.fly_speed", flySpeed_);
  tuning.bind("camera.fly_speed_height", flySpeedHeight_);
  tuning.bind("camera.fly_fast", flyFast_);

  // Bound at a rate of 1 and scaled in update(), by the speed for the height.
  Input& input = context.input();
  move_ = input.addAxis2D("fly", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
  rise_ = input.addAxis("rise", {KeyPair{Key::Q, Key::E, 1.0f}, TriggerPair{ControllerTrigger::Left, ControllerTrigger::Right, 1.0f}});
  fast_ = input.addButton("fly_fast", {Key::LeftShift, Key::RightShift});
}

void FlyCamera::update(IslandContext& context, float height) {
  look_.update(context);
  Input& input = context.input();
  float speed = (flySpeed_ + flySpeedHeight_ * std::max(height, 0.0f)) * (input.held(fast_) ? flyFast_ : 1.0f);
  // Forward and sideways stay level, whichever way it looks up or down.
  glm::vec3 facing = look_.facing();
  glm::vec3 forward = glm::normalize(glm::vec3(facing.x, 0.0f, facing.z));
  glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
  glm::vec2 move = input.value(move_);
  position_ += (forward * move.y + right * move.x + glm::vec3(0.0f, input.value(rise_), 0.0f)) * speed;
}

void FlyCamera::place(render::Camera& camera) const { look_.place(camera, position_); }

}  // namespace archipelago::kits
