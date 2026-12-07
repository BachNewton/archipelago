#include <archipelago/physics/world.hpp>

// Jolt.h must come first.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <unordered_map>
#include <mutex>
#include <thread>

namespace archipelago::physics {
namespace {

// Static bodies never collide with each other, which saves the simulation a lot of work.
namespace Layers {
constexpr JPH::ObjectLayer Static = 0;
constexpr JPH::ObjectLayer Moving = 1;
}  // namespace Layers

namespace BroadPhaseLayers {
constexpr JPH::BroadPhaseLayer Static(0);
constexpr JPH::BroadPhaseLayer Moving(1);
constexpr JPH::uint Count = 2;
}  // namespace BroadPhaseLayers

class BroadPhaseLayerMap final : public JPH::BroadPhaseLayerInterface {
 public:
  JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }
  JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
    return layer == Layers::Static ? BroadPhaseLayers::Static : BroadPhaseLayers::Moving;
  }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
    return layer == BroadPhaseLayers::Static ? "Static" : "Moving";
  }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override {
    return layer == Layers::Moving || broadPhaseLayer == BroadPhaseLayers::Moving;
  }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
    return a == Layers::Moving || b == Layers::Moving;
  }
};

// Jolt's global setup, shared by every World alive at once.
class JoltRuntime {
 public:
  JoltRuntime() {
    std::scoped_lock lock(mutex());
    if (users()++ == 0) {
      JPH::RegisterDefaultAllocator();
      JPH::Factory::sInstance = new JPH::Factory();
      JPH::RegisterTypes();
    }
  }
  ~JoltRuntime() {
    std::scoped_lock lock(mutex());
    if (--users() == 0) {
      JPH::UnregisterTypes();
      delete JPH::Factory::sInstance;
      JPH::Factory::sInstance = nullptr;
    }
  }
  JoltRuntime(const JoltRuntime&) = delete;
  JoltRuntime& operator=(const JoltRuntime&) = delete;

 private:
  static std::mutex& mutex() {
    static std::mutex m;
    return m;
  }
  static int& users() {
    static int count = 0;
    return count;
  }
};

int workerThreads() {
  return static_cast<int>(std::max(1u, std::thread::hardware_concurrency()) - 1);
}

JPH::Vec3 toJolt(glm::vec3 v) { return JPH::Vec3(v.x, v.y, v.z); }
JPH::Quat toJolt(glm::quat q) { return JPH::Quat(q.x, q.y, q.z, q.w); }
JPH::BodyID toJolt(Body body) { return JPH::BodyID(body.id); }

constexpr JPH::uint kMaxBodies = 16384;
constexpr JPH::uint kMaxBodyPairs = 16384;
constexpr JPH::uint kMaxContactConstraints = 16384;
constexpr std::size_t kTempMemoryBytes = 32 * 1024 * 1024;

}  // namespace

struct World::Impl {
  JoltRuntime runtime;  // first, so Jolt is set up before the members below and torn down after
  JPH::TempAllocatorImpl tempAllocator{kTempMemoryBytes};
  JPH::JobSystemThreadPool jobs{JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerThreads()};
  BroadPhaseLayerMap broadPhaseLayers;
  ObjectVsBroadPhase objectVsBroadPhase;
  ObjectPairs objectPairs;
  JPH::PhysicsSystem system;
  std::unordered_map<std::uint32_t, Pose> previous;  // every body's pose before the latest step
  float blend = 1.0f;

  Impl() {
    system.Init(kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints, broadPhaseLayers, objectVsBroadPhase, objectPairs);
  }
};

World::World() : impl_(std::make_unique<Impl>()) {}
World::~World() = default;

Body World::addBox(const BoxDesc& box) {
  bool isStatic = box.motion == Motion::Static;
  JPH::Ref<JPH::Shape> shape = new JPH::BoxShape(toJolt(box.halfExtents));
  JPH::BodyCreationSettings settings(shape.GetPtr(), JPH::RVec3(box.position.x, box.position.y, box.position.z),
                                     toJolt(box.rotation), isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
                                     isStatic ? Layers::Static : Layers::Moving);
  settings.mLinearVelocity = toJolt(box.linearVelocity);
  settings.mAngularVelocity = toJolt(box.angularVelocity);
  JPH::BodyID id = impl_->system.GetBodyInterface().CreateAndAddBody(
      settings, isStatic ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
  return Body{id.GetIndexAndSequenceNumber()};
}

void World::remove(Body body) {
  impl_->previous.erase(body.id);
  JPH::BodyInterface& bodies = impl_->system.GetBodyInterface();
  bodies.RemoveBody(toJolt(body));
  bodies.DestroyBody(toJolt(body));
}

Pose World::pose(Body body) const {
  Pose latest = simulatedPose(body);
  auto previous = impl_->previous.find(body.id);
  if (previous == impl_->previous.end()) return latest;
  return Pose{glm::mix(previous->second.position, latest.position, impl_->blend),
              glm::slerp(previous->second.rotation, latest.rotation, impl_->blend)};
}

Pose World::simulatedPose(Body body) const {
  JPH::RVec3 position;
  JPH::Quat rotation;
  impl_->system.GetBodyInterface().GetPositionAndRotation(toJolt(body), position, rotation);
  return Pose{
      glm::vec3(static_cast<float>(position.GetX()), static_cast<float>(position.GetY()), static_cast<float>(position.GetZ())),
      glm::quat(rotation.GetW(), rotation.GetX(), rotation.GetY(), rotation.GetZ()),
  };
}

void World::step(float seconds) {
  JPH::BodyIDVector ids;
  impl_->system.GetBodies(ids);
  impl_->previous.clear();
  for (JPH::BodyID id : ids) {
    Body body{id.GetIndexAndSequenceNumber()};
    impl_->previous.emplace(body.id, simulatedPose(body));
  }
  impl_->system.Update(seconds, 1, &impl_->tempAllocator, &impl_->jobs);
}

void World::setGravity(glm::vec3 gravity) { impl_->system.SetGravity(toJolt(gravity)); }

glm::vec3 World::gravity() const {
  JPH::Vec3 g = impl_->system.GetGravity();
  return glm::vec3(g.GetX(), g.GetY(), g.GetZ());
}

void World::setBlend(float blend) { impl_->blend = std::clamp(blend, 0.0f, 1.0f); }

}  // namespace archipelago::physics
