#pragma once

#include <archipelago/engine/app.hpp>

#include "render/vulkan.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <stdexcept>
#include <string>

namespace archipelago {

struct SdlSession {
  SdlSession() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) throw std::runtime_error(std::string("Starting SDL: ") + SDL_GetError());
  }
  ~SdlSession() { SDL_Quit(); }
  SdlSession(const SdlSession&) = delete;
  SdlSession& operator=(const SdlSession&) = delete;
};

struct WindowDeleter {
  void operator()(SDL_Window* window) const { SDL_DestroyWindow(window); }
};

// The time between the refreshes of the display the window is on, or 0 if unknown.
inline float displayInterval(SDL_Window* window) {
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  return mode && mode->refresh_rate > 0.0f ? 1.0f / mode->refresh_rate : 0.0f;
}

inline VkExtent2D pixelSize(SDL_Window* window) {
  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(window, &width, &height);
  return {static_cast<std::uint32_t>(std::max(width, 0)), static_cast<std::uint32_t>(std::max(height, 0))};
}

inline bool isMouseEvent(const SDL_Event& event) {
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      return true;
    default:
      return false;
  }
}

inline bool isKeyDown(const SDL_Event& event, SDL_Scancode key) {
  return event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == key;
}

// F11 and Alt+Enter switch between a window and borderless fullscreen, in every program.
inline void handleFullscreenKeys(const SDL_Event& event, SDL_Window* window) {
  if (isKeyDown(event, SDL_SCANCODE_F11) || (isKeyDown(event, SDL_SCANCODE_RETURN) && (event.key.mod & SDL_KMOD_ALT))) {
    bool fullscreen = SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN;
    SDL_SetWindowFullscreen(window, !fullscreen);
  }
}

// Shows or hides the window; shown, it comes to the front.
inline void setWindowVisible(SDL_Window* window, bool visible) {
  if (visible) {
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
  } else {
    SDL_HideWindow(window);
  }
}

// The system's cursor shapes, made when first used.
class CursorShapes {
 public:
  CursorShapes() = default;
  ~CursorShapes() {
    if (crosshair_) SDL_DestroyCursor(crosshair_);
  }
  CursorShapes(const CursorShapes&) = delete;
  CursorShapes& operator=(const CursorShapes&) = delete;

  void set(Cursor cursor) {
    if (cursor == Cursor::Crosshair) {
      if (!crosshair_) crosshair_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
      if (crosshair_) SDL_SetCursor(crosshair_);
    } else {
      SDL_SetCursor(SDL_GetDefaultCursor());
    }
  }

 private:
  SDL_Cursor* crosshair_ = nullptr;
};

inline bool windowFocused(SDL_Window* window) { return (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0; }

inline bool windowShowsNothing(SDL_Window* window, VkExtent2D pixels) {
  return pixels.width == 0 || pixels.height == 0 || (SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN));
}

}  // namespace archipelago
