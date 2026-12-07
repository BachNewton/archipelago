#include <archipelago/core/dialog.hpp>

#include <SDL3/SDL.h>

namespace archipelago {

void showErrorDialog(const std::string& title, const std::string& message) {
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr);
}

}  // namespace archipelago
