#include <archipelago/animation/animation.hpp>

#include <algorithm>
#include <cmath>

namespace archipelago::animation {

glm::mat4 Transform::matrix() const {
  glm::mat4 m = glm::mat4_cast(rotation);
  m[0] *= scale.x;
  m[1] *= scale.y;
  m[2] *= scale.z;
  m[3] = glm::vec4(translation, 1.0f);
  return m;
}

int Skeleton::find(const std::string& name) const {
  for (std::size_t i = 0; i < bones.size(); ++i) {
    if (bones[i].name == name) return static_cast<int>(i);
  }
  return -1;
}

namespace {

Transform mix(const Transform& a, const Transform& b, float share) {
  return {glm::mix(a.translation, b.translation, share), glm::slerp(a.rotation, b.rotation, share), glm::mix(a.scale, b.scale, share)};
}

}  // namespace

Pose Clip::sample(float time) const {
  if (frames.empty()) return {};
  if (frames.size() == 1 || duration <= 0.0f) return frames.front();
  float looped = std::fmod(time, duration);
  if (looped < 0.0f) looped += duration;
  float at = looped * framesPerSecond;
  auto first = std::min(static_cast<std::size_t>(at), frames.size() - 1);
  std::size_t second = std::min(first + 1, frames.size() - 1);
  return blend(frames[first], frames[second], at - static_cast<float>(first));
}

Pose blend(const Pose& from, const Pose& to, float share) {
  if (share >= 1.0f || to.size() != from.size()) return to;
  if (share <= 0.0f) return from;
  Pose mixed(from.size());
  for (std::size_t i = 0; i < from.size(); ++i) mixed[i] = mix(from[i], to[i], share);
  return mixed;
}

std::vector<glm::mat4> skinning(const Skeleton& skeleton, const Pose& pose) {
  std::vector<glm::mat4> world(skeleton.bones.size());
  std::vector<glm::mat4> matrices(skeleton.bones.size());
  for (std::size_t i = 0; i < skeleton.bones.size(); ++i) {
    const Skeleton::Bone& bone = skeleton.bones[i];
    glm::mat4 local = (i < pose.size() ? pose[i] : bone.rest).matrix();
    world[i] = (bone.parent >= 0 ? world[static_cast<std::size_t>(bone.parent)] : bone.above) * local;
    matrices[i] = world[i] * bone.inverseBind;
  }
  return matrices;
}

}  // namespace archipelago::animation
