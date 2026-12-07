#include "runtime/window_icon.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

namespace archipelago {

void setWindowIcon(SDL_Window* window, std::span<const unsigned char> png) {
  if (png.empty()) return;
  int width = 0, height = 0, channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, &channels, 4);
  if (!pixels) return;
  if (SDL_Surface* surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * 4)) {
    SDL_SetWindowIcon(window, surface);
    SDL_DestroySurface(surface);
  }
  stbi_image_free(pixels);
}

}  // namespace archipelago
