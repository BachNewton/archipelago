#pragma once

#include <archipelago/engine/island.hpp>
#include <archipelago/render/scene.hpp>

#include <glm/vec3.hpp>

namespace archipelago::kits {

// A camera circling a point. Looking right or up turns the view that way: with the mouse while
// its right button is held, with WASD or the arrow keys, or with either stick. The mouse wheel,
// E and Q, or the triggers zoom. Its speeds are tuning values, under [camera] in the island's
// tuning.toml:
//
//   turn_speed = 1.8          # radians a second, from the keys
//   stick_turn_speed = 2.4    # radians a second, from a stick at full tilt
//   mouse_turn = 0.005        # radians per pixel the mouse moves
//   zoom_speed = 14.0         # meters a second, from keys and triggers
class OrbitCamera {
 public:
  struct Settings {
    float yaw = 0.0f;       // radians around the point, 0 looking along -z
    float pitch = 0.3f;     // radians above the point
    float distance = 20.0f;  // meters from it
    float minPitch = 0.05f, maxPitch = 1.45f;
    float minDistance = 5.0f, maxDistance = 70.0f;
  };

  // Declares its input actions and tuning values; call from the island's start().
  void start(IslandContext& context, Settings settings);
  // Turns and zooms by this frame's input; call from the island's update().
  void update(IslandContext& context);
  // Places the camera, looking at `target`.
  void place(render::Camera& camera, glm::vec3 target) const;

  float yaw() const { return settings_.yaw; }
  float pitch() const { return settings_.pitch; }
  float distance() const { return settings_.distance; }

 private:
  Settings settings_;
  float turnSpeed_ = 1.8f;
  float stickTurnSpeed_ = 2.4f;
  float mouseTurn_ = 0.005f;
  float zoomSpeed_ = 14.0f;
  input::Axis2DAction lookMouse_{}, lookKeys_{}, lookStick_{};
  input::AxisAction zoom_{};
};

}  // namespace archipelago::kits
