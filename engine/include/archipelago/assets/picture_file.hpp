#pragma once

#include <archipelago/render/scene.hpp>

#include <filesystem>
#include <memory>

namespace archipelago::assets {

// Reads a picture file, PNG or JPEG, into a texture. `color` says it's a picture of colors, in
// sRGB, rather than data such as a normal map or a roughness map. Throws std::runtime_error,
// naming the file, if it can't.
std::shared_ptr<render::Texture> loadPicture(const std::filesystem::path& path, bool color);

}  // namespace archipelago::assets
