#include <archipelago/assets/picture_file.hpp>

// The engine's one copy of stb_image, which reads the pictures in models, icons and files: PNG
// and JPEG, the formats free assets come in.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include <stb_image.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace archipelago::assets {

std::shared_ptr<render::Texture> loadPicture(const std::filesystem::path& path, bool color) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("Couldn't open the picture " + path.string());
  std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  int width = 0, height = 0, channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 4);
  if (!pixels) throw std::runtime_error("Couldn't read the picture " + path.string() + ": " + stbi_failure_reason());
  auto texture = std::make_shared<render::Texture>();
  texture->width = static_cast<std::uint32_t>(width);
  texture->height = static_cast<std::uint32_t>(height);
  texture->rgba.assign(pixels, pixels + std::size_t{texture->width} * texture->height * 4);
  texture->color = color;
  stbi_image_free(pixels);
  return texture;
}

}  // namespace archipelago::assets
