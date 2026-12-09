#pragma once

#include <archipelago/engine/island.hpp>
#include <archipelago/render/scene.hpp>

#include <glm/vec3.hpp>

namespace archipelago::kits {

// A camera that turns in place, as a person looks around: with the mouse while its right button is
// held, with the arrow keys, or with the right stick; and, for an island with nothing else for them
// to do, with WASD and the left stick too. Where the camera is, the island decides: it can stand
// still or fly. Its speeds are tuning values, under [camera] in the island's tuning.toml:
//
//   mouse_turn = 0.004        # radians per pixel the mouse moves
//   key_turn_speed = 1.5      # radians a second, from the keys
//   stick_turn_speed = 2.0    # radians a second, from a stick at full tilt
class LookCamera {
 public:
  struct Settings {
    float yaw = 0.0f;    // radians around the vertical, 0 facing along +z
    float pitch = 0.0f;  // radians above level
    float minPitch = -1.5f, maxPitch = 1.5f;
    bool turnWithMoveKeys = false;  // WASD and the left stick turn it as well
  };

  // Declares its input actions and tuning values; call from the island's start().
  void start(IslandContext& context, Settings settings);
  // Turns by this frame's input; call from the island's update().
  void update(IslandContext& context);
  // Places the camera at `eye`, facing the way it's turned.
  void place(render::Camera& camera, glm::vec3 eye) const;

  // The way it faces, one meter long.
  glm::vec3 facing() const;
  // Turns it to face this way.
  void face(glm::vec3 direction);

 private:
  Settings settings_;
  input::Axis2DAction turnMouse_{}, turnKeys_{}, turnStick_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  float mouseTurn_ = 0.004f;
  float keyTurnSpeed_ = 1.5f;
  float stickTurnSpeed_ = 2.0f;
};

}  // namespace archipelago::kits
