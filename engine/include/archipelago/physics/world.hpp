#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace archipelago::physics {

struct Body {
  std::uint32_t id;
};

enum class Motion : std::uint8_t { Static, Dynamic };

// How a moving body behaves. By default it slows a little over time, as if through air, and
// sleeps once it's still, which costs nothing until something wakes it.
struct Behavior {
  float linearDamping = 0.05f;   // the share of its speed it loses a second
  float angularDamping = 0.05f;  // the share of its spin it loses a second
  bool canSleep = true;
  float density = 1000.0f;  // kilograms per cubic meter
};

struct BoxDesc {
  glm::vec3 halfExtents{0.5f};
  glm::vec3 position{0.0f};
  glm::quat rotation = glm::identity<glm::quat>();
  Motion motion = Motion::Dynamic;
  glm::vec3 linearVelocity{0.0f};
  glm::vec3 angularVelocity{0.0f};
  Behavior behavior{};
};

// A body made of convex parts, each the smallest convex shape around its points, in the body's
// own space. Parts may overlap. Parts too thin for the simulation are left out; a body with no
// part left can't be made.
struct HullsDesc {
  std::vector<std::vector<glm::vec3>> parts;
  glm::vec3 position{0.0f};
  glm::quat rotation = glm::identity<glm::quat>();
  Motion motion = Motion::Dynamic;
  glm::vec3 linearVelocity{0.0f};
  glm::vec3 angularVelocity{0.0f};
  Behavior behavior{};
};

// A body's shape of convex parts, built ahead of the body: building one takes a while for many
// parts, so it can be done on another thread, and adding a body with it is quick.
class HullsShape {
 public:
  struct Impl;
  explicit HullsShape(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}
  const Impl& impl() const { return *impl_; }

 private:
  std::shared_ptr<const Impl> impl_;
};

struct RayHit {
  Body body;
  glm::vec3 position;
  glm::vec3 normal;  // the surface's, pointing out of the body
};

struct Pose {
  glm::vec3 position;
  glm::quat rotation;
};

// A physics simulation. It steps at a fixed rate on worker threads, and gives the same result
// every time it runs the same steps.
class World {
 public:
  // How many bodies it holds, and how many of them are awake: sleeping bodies cost nothing to
  // step, so awake ones are its work.
  struct Counts {
    std::uint32_t bodies = 0;
    std::uint32_t awake = 0;
  };

  // Where a world's steps are worked out. The result is the same either way.
  enum class Threads : std::uint8_t {
    Workers,  // on this thread with a worker on every other core
    Caller,   // on this thread alone: for stepping a small world as fast as it goes. Steps taken much
              // faster than real time leave work queued for workers a busy machine hasn't run, and a
              // full queue stops a debug build.
  };

  explicit World(Threads threads = Threads::Workers);
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;

  Body addBox(const BoxDesc& box);
  // Nothing if no part of the body could be made.
  std::optional<Body> addHulls(const HullsDesc& hulls);
  // Builds a shape of convex parts, as addHulls would, on any thread; nothing if no part could be
  // made. `density` is in kilograms per cubic meter.
  static std::optional<HullsShape> buildHulls(const std::vector<std::vector<glm::vec3>>& parts, float density);
  // A body with a shape built ahead; the description's parts and density are left unused.
  Body addHulls(const HullsShape& shape, const HullsDesc& placement);
  void remove(Body body);

  // The first body a straight line from `from` to `to` meets, as of the latest step.
  std::optional<RayHit> castRay(glm::vec3 from, glm::vec3 to) const;
  // A sudden push, in newton-seconds, at a point in the world: off the center of mass, it also spins.
  void addImpulse(Body body, glm::vec3 impulse, glm::vec3 at);
  glm::vec3 centerOfMass(Body body) const;
  glm::vec3 linearVelocity(Body body) const;
  glm::vec3 angularVelocity(Body body) const;  // radians a second, about the center of mass
  void setVelocity(Body body, glm::vec3 linear, glm::vec3 angular);
  float mass(Body body) const;

  // Where a body is shown: blended between its last two steps, so motion looks even at any
  // frame rate, however it lines up with the steps.
  Pose pose(Body body) const;
  // Where the simulation has a body as of its latest step, for island rules.
  Pose simulatedPose(Body body) const;

  void step(float seconds);
  void setGravity(glm::vec3 gravity);
  glm::vec3 gravity() const;
  Counts counts() const;
  // How far the frame being shown is from the previous step to the latest one, from 0 to 1.
  // The engine sets it every frame.
  void setBlend(float blend);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace archipelago::physics
