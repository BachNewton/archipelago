#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

namespace archipelago::animation {

// Where a bone is relative to its parent: moved, then turned, then sized, applied in reverse.
struct Transform {
  glm::vec3 translation{0.0f};
  glm::quat rotation = glm::identity<glm::quat>();
  glm::vec3 scale{1.0f};

  glm::mat4 matrix() const;
};

// The bones a model bends by, parents before their children.
struct Skeleton {
  struct Bone {
    std::string name;
    int parent = -1;              // index into bones, or -1 for a bone at the top
    glm::mat4 above{1.0f};        // for a bone at the top: from its space to the model's
    Transform rest;               // where it is when the model isn't animated
    glm::mat4 inverseBind{1.0f};  // from the model's space to the bone's, in the pose the mesh was made in
  };
  std::vector<Bone> bones;
  int root = -1;  // the bone that carries the whole body (a Mixamo character's hips), whose travel is taken out

  int find(const std::string& name) const;
};

// Every bone's transform, relative to its parent, at one moment.
using Pose = std::vector<Transform>;

// An animation for one skeleton: a pose for each of its frames, looping from the last back to the
// first. The ground the root covers is taken out of it and kept as `travel`, and so is how far it
// turns about the vertical, as `turn`: the clip plays in place, facing one way, and whoever plays
// it moves and turns the model by that much, keeping its feet and the ground in step.
struct Clip {
  std::string name;
  float framesPerSecond = 30.0f;
  float duration = 0.0f;   // seconds; the last frame is at this time and matches the first
  std::vector<Pose> frames;
  glm::vec3 travel{0.0f};  // meters a second the root covers along the ground, in the model's space
  float turn = 0.0f;       // radians a second the root turns about the vertical, toward +x from +z

  // The pose at `time` seconds in, looping, blended between the frames either side.
  Pose sample(float time) const;
};

// The pose `share` of the way from `from` to `to`: 0 is `from`, 1 is `to`. Poses of different
// skeletons don't blend: that gives `to`.
Pose blend(const Pose& from, const Pose& to, float share);

// The matrices that bend a mesh into `pose`: for each bone, from the model's space in the pose the
// mesh was made in, to the model's space now.
std::vector<glm::mat4> skinning(const Skeleton& skeleton, const Pose& pose);

}  // namespace archipelago::animation
