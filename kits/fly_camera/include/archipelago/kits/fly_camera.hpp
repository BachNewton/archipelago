#pragma once

#include <archipelago/engine/island.hpp>
#include <archipelago/kits/look_camera.hpp>
#include <archipelago/render/scene.hpp>

#include <glm/vec3.hpp>

namespace archipelago::kits {

// A camera that flies anywhere: it looks around as the look camera does (the mouse while its right
// button is held, the arrow keys, the right stick), moves with WASD or the left stick the way it
// faces, level with the ground, and rises and sinks with E and Q or the triggers; Shift flies
// faster. It flies faster the higher it is, so it crosses a scene seen from above as readily as it
// creeps along a surface up close. Where it may not go (into the ground, say), the island keeps it
// out with setPosition. Its speeds are tuning values, under [camera] in the island's tuning.toml,
// with the look camera's:
//
//   fly_speed = 3.0          # meters a second near the ground
//   fly_speed_height = 0.8   # meters a second more for each meter of height
//   fly_fast = 4.0           # times faster with Shift held
class FlyCamera {
 public:
  struct Settings {
    glm::vec3 position{0.0f, 2.0f, 0.0f};
    float yaw = 0.0f;    // radians around the vertical, 0 facing along +z
    float pitch = 0.0f;  // radians above level
  };

  // Declares its input actions and tuning values; call from the island's start().
  void start(IslandContext& context, Settings settings);
  // Turns and moves by this frame's input, `height` meters above whatever is below it; call from
  // the island's update().
  void update(IslandContext& context, float height);
  // Places the camera where it is, facing the way it's turned.
  void place(render::Camera& camera) const;

  glm::vec3 position() const { return position_; }
  void setPosition(glm::vec3 position) { position_ = position; }
  // Turns it to face this way.
  void face(glm::vec3 direction) { look_.face(direction); }
  // The way it faces, a unit vector.
  glm::vec3 facing() const { return look_.facing(); }

 private:
  LookCamera look_;
  glm::vec3 position_{0.0f};
  input::Axis2DAction move_{};
  input::AxisAction rise_{};
  input::ButtonAction fast_{};

  // Tuning: defaults, until tuning.toml says otherwise.
  float flySpeed_ = 3.0f;
  float flySpeedHeight_ = 0.8f;
  float flyFast_ = 4.0f;
};

}  // namespace archipelago::kits
