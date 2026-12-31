#include <archipelago/physics/world.hpp>

// Jolt.h must come first.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <string>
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
glm::vec3 toGlm(JPH::Vec3 v) { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }

// How round a convex part's edges may be: Jolt keeps a thin rounded margin around convex shapes,
// which makes collisions robust; small, so parts look and collide like their points.
constexpr float kConvexRadius = 0.01f;

void applyBehavior(JPH::BodyCreationSettings& settings, const Behavior& behavior) {
  settings.mLinearDamping = behavior.linearDamping;
  settings.mAngularDamping = behavior.angularDamping;
  settings.mAllowSleeping = behavior.canSleep;
}

constexpr JPH::uint kMaxBodies = 16384;
constexpr JPH::uint kMaxBodyPairs = 16384;
constexpr JPH::uint kMaxContactConstraints = 16384;
constexpr std::size_t kTempMemoryBytes = 32 * 1024 * 1024;

}  // namespace

struct HullsShape::Impl {
  JoltRuntime runtime;  // first, so Jolt stays set up until the shape is gone
  JPH::Ref<JPH::Shape> shape;
};

struct World::Impl {
  JoltRuntime runtime;  // first, so Jolt is set up before the members below and torn down after
  JPH::TempAllocatorImpl tempAllocator{kTempMemoryBytes};
  JPH::JobSystemThreadPool jobs;
  BroadPhaseLayerMap broadPhaseLayers;
  ObjectVsBroadPhase objectVsBroadPhase;
  ObjectPairs objectPairs;
  JPH::PhysicsSystem system;
  std::unordered_map<std::uint32_t, Pose> previous;  // every body's pose before the latest step
  float blend = 1.0f;

  explicit Impl(Threads threads)
      : jobs(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads == Threads::Workers ? workerThreads() : 0) {
    system.Init(kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints, broadPhaseLayers, objectVsBroadPhase, objectPairs);
  }
};

World::World(Threads threads) : impl_(std::make_unique<Impl>(threads)) {}
World::~World() = default;

Body World::addBox(const BoxDesc& box) {
  bool isStatic = box.motion == Motion::Static;
  JPH::Ref<JPH::BoxShape> shape = new JPH::BoxShape(toJolt(box.halfExtents));
  shape->SetDensity(box.behavior.density);
  JPH::BodyCreationSettings settings(shape.GetPtr(), JPH::RVec3(box.position.x, box.position.y, box.position.z),
                                     toJolt(box.rotation), isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
                                     isStatic ? Layers::Static : Layers::Moving);
  settings.mLinearVelocity = toJolt(box.linearVelocity);
  settings.mAngularVelocity = toJolt(box.angularVelocity);
  applyBehavior(settings, box.behavior);
  JPH::BodyID id = impl_->system.GetBodyInterface().CreateAndAddBody(
      settings, isStatic ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
  return Body{id.GetIndexAndSequenceNumber()};
}

std::optional<Body> World::addHulls(const HullsDesc& hulls) {
  std::optional<HullsShape> shape = buildHulls(hulls.parts, hulls.behavior.density);
  if (!shape) return std::nullopt;
  return addHulls(*shape, hulls);
}

std::optional<HullsShape> World::buildHulls(const std::vector<std::vector<glm::vec3>>& parts, float density) {
  JoltRuntime runtime;  // Jolt's types must be registered while shapes are built, on any thread
  std::vector<JPH::Ref<JPH::Shape>> made;
  for (const std::vector<glm::vec3>& points : parts) {
    JPH::Array<JPH::Vec3> joltPoints;
    joltPoints.reserve(points.size());
    for (glm::vec3 point : points) joltPoints.push_back(toJolt(point));
    JPH::ConvexHullShapeSettings part(joltPoints, kConvexRadius);
    part.mDensity = density;
    JPH::ShapeSettings::ShapeResult result = part.Create();
    if (result.IsValid()) made.push_back(result.Get());
  }
  if (made.empty()) return std::nullopt;
  auto impl = std::make_shared<HullsShape::Impl>();
  if (made.size() == 1) {
    impl->shape = made.front();
  } else {
    JPH::StaticCompoundShapeSettings compound;
    for (const auto& part : made) compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), part);
    JPH::ShapeSettings::ShapeResult result = compound.Create();
    if (!result.IsValid()) return std::nullopt;
    impl->shape = result.Get();
  }
  return HullsShape(std::move(impl));
}

Body World::addHulls(const HullsShape& built, const HullsDesc& hulls) {
  const JPH::Ref<JPH::Shape>& shape = built.impl().shape;
  bool isStatic = hulls.motion == Motion::Static;
  JPH::BodyCreationSettings settings(shape, JPH::RVec3(hulls.position.x, hulls.position.y, hulls.position.z),
                                     toJolt(hulls.rotation), isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
                                     isStatic ? Layers::Static : Layers::Moving);
  settings.mLinearVelocity = toJolt(hulls.linearVelocity);
  settings.mAngularVelocity = toJolt(hulls.angularVelocity);
  applyBehavior(settings, hulls.behavior);
  JPH::BodyID id = impl_->system.GetBodyInterface().CreateAndAddBody(
      settings, isStatic ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
  return Body{id.GetIndexAndSequenceNumber()};
}

std::optional<RayHit> World::castRay(glm::vec3 from, glm::vec3 to) const {
  JPH::RRayCast ray(JPH::RVec3(from.x, from.y, from.z), toJolt(to - from));
  JPH::RayCastResult result;
  if (!impl_->system.GetNarrowPhaseQuery().CastRay(ray, result)) return std::nullopt;
  JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
  RayHit hit{Body{result.mBodyID.GetIndexAndSequenceNumber()},
             glm::vec3(static_cast<float>(point.GetX()), static_cast<float>(point.GetY()), static_cast<float>(point.GetZ())),
             glm::vec3(0.0f)};
  JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), result.mBodyID);
  if (lock.Succeeded()) hit.normal = toGlm(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
  return hit;
}

void World::addImpulse(Body body, glm::vec3 impulse, glm::vec3 at) {
  impl_->system.GetBodyInterface().AddImpulse(toJolt(body), toJolt(impulse), JPH::RVec3(at.x, at.y, at.z));
}

glm::vec3 World::centerOfMass(Body body) const {
  JPH::RVec3 center = impl_->system.GetBodyInterface().GetCenterOfMassPosition(toJolt(body));
  return glm::vec3(static_cast<float>(center.GetX()), static_cast<float>(center.GetY()), static_cast<float>(center.GetZ()));
}

glm::vec3 World::linearVelocity(Body body) const {
  return toGlm(impl_->system.GetBodyInterface().GetLinearVelocity(toJolt(body)));
}

glm::vec3 World::angularVelocity(Body body) const {
  return toGlm(impl_->system.GetBodyInterface().GetAngularVelocity(toJolt(body)));
}

void World::setVelocity(Body body, glm::vec3 linear, glm::vec3 angular) {
  impl_->system.GetBodyInterface().SetLinearAndAngularVelocity(toJolt(body), toJolt(linear), toJolt(angular));
}

float World::mass(Body body) const {
  JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), toJolt(body));
  if (!lock.Succeeded() || !lock.GetBody().IsDynamic()) return 0.0f;
  return 1.0f / lock.GetBody().GetMotionProperties()->GetInverseMass();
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

World::Counts World::counts() const {
  return {impl_->system.GetNumBodies(), impl_->system.GetNumActiveBodies(JPH::EBodyType::RigidBody)};
}

void World::setBlend(float blend) { impl_->blend = std::clamp(blend, 0.0f, 1.0f); }

}  // namespace archipelago::physics
