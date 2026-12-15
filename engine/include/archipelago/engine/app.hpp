#pragma once

#include <archipelago/input/input.hpp>
#include <archipelago/ui/interface.hpp>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <functional>

namespace archipelago {

// The mouse cursor's shape over the window.
enum class Cursor : std::uint8_t { Arrow, Crosshair };

// What an app gets from the engine while it runs. Islands get this and more (see IslandContext).
class AppContext {
 public:
  struct Window {
    std::function<void(bool)> setVisible;
    std::function<bool()> focused;
    std::function<glm::vec2()> size;
    std::function<void(Cursor)> setCursor;
  };

  AppContext(input::Input& input, ui::Interface& ui, Window window) : input_(input), ui_(ui), window_(std::move(window)) {}

  input::Input& input() { return input_; }
  ui::Interface& ui() { return ui_; }

  // Hides the window, or shows it again; the program keeps running either way.
  void setWindowVisible(bool visible) {
    if (window_.setVisible) window_.setVisible(visible);
  }
  // Whether the window has the keyboard's focus.
  bool windowFocused() const { return window_.focused && window_.focused(); }
  // The size of the window's picture, in pixels.
  glm::vec2 windowSize() const { return window_.size ? window_.size() : glm::vec2(0.0f); }
  void setCursor(Cursor cursor) {
    if (window_.setCursor) window_.setCursor(cursor);
  }

  // Ends the run; the process exits with `exitCode`.
  void quit(int exitCode = 0) {
    quitRequested_ = true;
    exitCode_ = exitCode;
  }
  bool quitRequested() const { return quitRequested_; }
  int exitCode() const { return exitCode_; }

 private:
  input::Input& input_;
  ui::Interface& ui_;
  Window window_;
  bool quitRequested_ = false;
  int exitCode_ = 0;
};

// A program that's only an interface, such as the launcher: a window with UI documents over a
// plain background, and input. No 3D scene, no physics.
class App {
 public:
  virtual ~App() = default;

  // Called once: declare input actions and load documents.
  virtual void start(AppContext& context) = 0;
  // Called with the time since the previous call: every frame while what the window shows changes,
  // and otherwise on every input and at least ten times a second, including while it's hidden.
  virtual void update(AppContext& context, float seconds) = 0;
  // The color behind the documents, linear RGB.
  virtual glm::vec3 background() const { return {0.010f, 0.014f, 0.022f}; }
};

}  // namespace archipelago
