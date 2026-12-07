#pragma once

#include "render/renderer.hpp"

#include <filesystem>

namespace archipelago::render {

// Writes pixels to a PNG file, creating its folder if needed.
void writePng(const std::filesystem::path& path, const Pixels& pixels);

}  // namespace archipelago::render
