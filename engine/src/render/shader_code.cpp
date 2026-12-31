#include "render/shader_code.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#if !defined(ARCHIPELAGO_SHADER_BUILD_DIR)
namespace archipelago::shaders {
extern const unsigned char lit[];
extern const std::size_t lit_size;
extern const unsigned char sky[];
extern const std::size_t sky_size;
extern const unsigned char ui[];
extern const std::size_t ui_size;
extern const unsigned char atmosphere[];
extern const std::size_t atmosphere_size;
extern const unsigned char finish[];
extern const std::size_t finish_size;
extern const unsigned char water[];
extern const std::size_t water_size;
extern const unsigned char waves[];
extern const std::size_t waves_size;
extern const unsigned char clouds[];
extern const std::size_t clouds_size;
extern const unsigned char shore[];
extern const std::size_t shore_size;
}  // namespace archipelago::shaders
#endif

namespace archipelago::render {
namespace {

std::vector<std::uint32_t> words(const unsigned char* bytes, std::size_t size) {
  std::vector<std::uint32_t> code(size / 4);
  std::memcpy(code.data(), bytes, code.size() * 4);
  return code;
}

}  // namespace

std::vector<std::uint32_t> shaderCode(std::string_view name) {
#if defined(ARCHIPELAGO_SHADER_BUILD_DIR)
  std::filesystem::path path = std::filesystem::path(ARCHIPELAGO_SHADER_BUILD_DIR) / (std::string(name) + ".spv");
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("Missing compiled shader " + path.string());
  std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  return words(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
#else
  if (name == "lit") return words(shaders::lit, shaders::lit_size);
  if (name == "sky") return words(shaders::sky, shaders::sky_size);
  if (name == "ui") return words(shaders::ui, shaders::ui_size);
  if (name == "atmosphere") return words(shaders::atmosphere, shaders::atmosphere_size);
  if (name == "finish") return words(shaders::finish, shaders::finish_size);
  if (name == "water") return words(shaders::water, shaders::water_size);
  if (name == "waves") return words(shaders::waves, shaders::waves_size);
  if (name == "clouds") return words(shaders::clouds, shaders::clouds_size);
  if (name == "shore") return words(shaders::shore, shaders::shore_size);
  throw std::runtime_error("No shader named " + std::string(name));
#endif
}

}  // namespace archipelago::render
