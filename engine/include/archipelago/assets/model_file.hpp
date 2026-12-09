#pragma once

#include <archipelago/animation/animation.hpp>
#include <archipelago/render/scene.hpp>

#include <cstddef>
#include <filesystem>
#include <vector>

namespace archipelago::assets {

// A 3D model read from a file, in meters with y up, as its maker posed it: a Mixamo character
// stands in its T-pose with its feet at the origin, facing +z.
struct ModelFile {
  // Its parts, each a mesh with its material, placed relative to the model: to stand it somewhere,
  // put that place's transform before each part's.
  std::vector<render::Model> parts;
  // The bones its parts bend by, if it has any: a part with bone weights is posed by giving it the
  // skeleton's skinning matrices.
  animation::Skeleton skeleton;
  // What it holds, to show.
  std::size_t triangles = 0;
  std::size_t bones = 0;
  std::size_t textures = 0;
};

// Reads an FBX file, with the pictures inside it or, failing that, beside it. Throws
// std::runtime_error, naming the file, if it can't.
ModelFile loadModel(const std::filesystem::path& path);

// Reads an animation from an FBX file for `skeleton`, matching bones by name: a Mixamo animation
// downloaded without the skin, for instance. Bones keep the skeleton's lengths and take only their
// turning from the file, except the root, which also takes its movement, less the ground it covers
// and the turning about the vertical (see Clip::travel and Clip::turn). Bones the file doesn't move stay at rest. Throws std::runtime_error, naming
// the file, if it can't read it or it holds no animation.
animation::Clip loadClip(const std::filesystem::path& path, const animation::Skeleton& skeleton);

}  // namespace archipelago::assets
