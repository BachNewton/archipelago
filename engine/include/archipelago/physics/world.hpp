#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>

namespace archipelago::physics {

struct Body {
  std::uint32_t id;
};

enum class Motion : std::uint8_t { Static, Dynamic };

struct BoxDesc {
  glm::vec3 halfExtents{0.5f};
  glm::vec3 position{0.0f};
  glm::quat rotation = glm::identity<glm::quat>();
  Motion motion = Motion::Dynamic;
  glm::vec3 linearVelocity{0.0f};
  glm::vec3 angularVelocity{0.0f};
};

struct Pose {
  glm::vec3 position;
  glm::quat rotation;
};

// A physics simulation. It steps at a fixed rate on worker threads, and gives the same result
// every time it runs the same steps.
class World {
 public:
  World();
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;

  Body addBox(const BoxDesc& box);
  void remove(Body body);

  // Where a body is shown: blended between its last two steps, so motion looks even at any
  // frame rate, however it lines up with the steps.
  Pose pose(Body body) const;
  // Where the simulation has a body as of its latest step, for island rules.
  Pose simulatedPose(Body body) const;

  void step(float seconds);
  void setGravity(glm::vec3 gravity);
  glm::vec3 gravity() const;
  // How far the frame being shown is from the previous step to the latest one, from 0 to 1.
  // The engine sets it every frame.
  void setBlend(float blend);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace archipelago::physics
