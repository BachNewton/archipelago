#include "render/png.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <stdexcept>

namespace archipelago::render {

void writePng(const std::filesystem::path& path, const Pixels& pixels) {
  if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
  int ok = stbi_write_png(path.string().c_str(), static_cast<int>(pixels.width), static_cast<int>(pixels.height), 4,
                          pixels.rgba.data(), static_cast<int>(pixels.width * 4));
  if (!ok) throw std::runtime_error("Couldn't write " + path.string());
}

}  // namespace archipelago::render
