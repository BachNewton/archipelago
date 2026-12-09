#include <archipelago/kits/orbit_camera.hpp>

#include <algorithm>
#include <cmath>

namespace archipelago::kits {

using namespace input;

void OrbitCamera::start(IslandContext& context, Settings settings) {
  settings_ = settings;
  Tuning& tuning = context.tuning();
  tuning.bind("camera.turn_speed", turnSpeed_);
  tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
  tuning.bind("camera.mouse_turn", mouseTurn_);
  tuning.bind("camera.zoom_speed", zoomSpeed_);

  // Each way of turning has its own speed in tuning, so the actions are bound at a rate of 1 and
  // scaled in update().
  Input& input = context.input();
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
}

void OrbitCamera::update(IslandContext& context) {
  Input& input = context.input();
  // The mouse reports pixels moved; keys and sticks report how long they've been held, this frame.
  glm::vec2 turn = input.value(lookMouse_) * mouseTurn_ + input.value(lookKeys_) * turnSpeed_ +
                   input.value(lookStick_) * stickTurnSpeed_;
  // The camera circles the point, so looking right moves it left and looking up moves it down.
  settings_.yaw -= turn.x;
  settings_.pitch = std::clamp(settings_.pitch - turn.y, settings_.minPitch, settings_.maxPitch);
  settings_.distance = std::clamp(settings_.distance + input.value(zoom_) * zoomSpeed_, settings_.minDistance, settings_.maxDistance);
}

void OrbitCamera::place(render::Camera& camera, glm::vec3 target) const {
  float yaw = settings_.yaw, pitch = settings_.pitch;
  camera.target = target;
  camera.position = target + settings_.distance * glm::vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch),
                                                            std::cos(yaw) * std::cos(pitch));
}

}  // namespace archipelago::kits
