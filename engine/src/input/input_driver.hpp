#pragma once

#include <archipelago/input/input.hpp>

#include <SDL3/SDL.h>

#include <vector>

namespace archipelago::input {

// Reads SDL's keyboard, mouse and controller events and works out the values of Inputs' actions
// from them. Several Inputs can share it: the island's, and the engine's own.
class InputDriver {
 public:
  explicit InputDriver(SDL_Window* window);
  ~InputDriver();
  InputDriver(const InputDriver&) = delete;
  InputDriver& operator=(const InputDriver&) = delete;

  void handle(const SDL_Event& event);
  // Works out every action's value for this frame from the devices' current state.
  void resolve(Input& input, float seconds);
  // Leaves every action released and still, for a frame in which something else has the input.
  // Buttons held meanwhile count again only once released and pressed anew.
  void idle(Input& input);
  // Makes buttons held right now count only once released and pressed anew: for when the
  // window comes back to the front with a button already down.
  void block(Input& input);
  // Finishes the frame, once every Input has been resolved or idled.
  void endFrame();

 private:
  bool controllerButton(ControllerButton button) const;
  float trigger(ControllerTrigger trigger) const;
  glm::vec2 stick(ControllerStick stick) const;

  SDL_Window* window_;
  std::vector<SDL_Gamepad*> gamepads_;
  glm::vec2 mouseMotion_{0.0f};  // y up, as actions have it
  float wheel_ = 0.0f;
  float wheelAcross_ = 0.0f;
  std::vector<Key> keysPressed_;
  Device lastDevice_ = Device::KeyboardMouse;
  bool relativeMouse_ = false;
  bool wantRelativeMouse_ = false;
};

}  // namespace archipelago::input
