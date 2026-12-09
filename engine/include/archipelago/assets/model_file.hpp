#pragma once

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
  // What it holds, to show.
  std::size_t triangles = 0;
  std::size_t bones = 0;
  std::size_t textures = 0;
};

// Reads an FBX file, with the pictures inside it or, failing that, beside it. Throws
// std::runtime_error, naming the file, if it can't.
ModelFile loadModel(const std::filesystem::path& path);

}  // namespace archipelago::assets
