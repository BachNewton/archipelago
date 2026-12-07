#pragma once

#include <SDL3/SDL.h>

#include <span>

namespace archipelago {

// Gives the window an icon from PNG bytes; does nothing if there are none or they don't decode.
void setWindowIcon(SDL_Window* window, std::span<const unsigned char> png);

}  // namespace archipelago
