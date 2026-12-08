#include "input/input_driver.hpp"

#include "input/input_state.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace archipelago::input {
namespace {

constexpr float kStickDeadZone = 0.15f;
constexpr float kAxisMax = 32767.0f;
constexpr Sint16 kControllerActivity = 16000;  // axis movement that counts as using the controller

template <class... Ts>
struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

SDL_Scancode toSdl(Key key) { return static_cast<SDL_Scancode>(key); }

int toSdl(MouseButton button) {
  switch (button) {
    case MouseButton::Left: return SDL_BUTTON_LEFT;
    case MouseButton::Middle: return SDL_BUTTON_MIDDLE;
    case MouseButton::Right: return SDL_BUTTON_RIGHT;
  }
  return SDL_BUTTON_LEFT;
}

SDL_GamepadButton toSdl(ControllerButton button) {
  switch (button) {
    case ControllerButton::South: return SDL_GAMEPAD_BUTTON_SOUTH;
    case ControllerButton::East: return SDL_GAMEPAD_BUTTON_EAST;
    case ControllerButton::West: return SDL_GAMEPAD_BUTTON_WEST;
    case ControllerButton::North: return SDL_GAMEPAD_BUTTON_NORTH;
    case ControllerButton::Back: return SDL_GAMEPAD_BUTTON_BACK;
    case ControllerButton::Start: return SDL_GAMEPAD_BUTTON_START;
    case ControllerButton::LeftStickPress: return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    case ControllerButton::RightStickPress: return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    case ControllerButton::LeftShoulder: return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    case ControllerButton::RightShoulder: return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    case ControllerButton::DpadUp: return SDL_GAMEPAD_BUTTON_DPAD_UP;
    case ControllerButton::DpadDown: return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    case ControllerButton::DpadLeft: return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    case ControllerButton::DpadRight: return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
  }
  return SDL_GAMEPAD_BUTTON_INVALID;
}

SDL_GamepadAxis toSdl(ControllerTrigger trigger) {
  return trigger == ControllerTrigger::Left ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
}

// Ignores small stick movement around the center, then rescales so the stick still reaches 1.
glm::vec2 applyDeadZone(glm::vec2 value) {
  float length = glm::length(value);
  if (length < kStickDeadZone) return glm::vec2(0.0f);
  float scaled = std::min(1.0f, (length - kStickDeadZone) / (1.0f - kStickDeadZone));
  return value / length * scaled;
}

}  // namespace

InputDriver::InputDriver(SDL_Window* window) : window_(window) {}

InputDriver::~InputDriver() {
  if (relativeMouse_) SDL_SetWindowRelativeMouseMode(window_, false);
  for (SDL_Gamepad* gamepad : gamepads_) SDL_CloseGamepad(gamepad);
}

void InputDriver::handle(const SDL_Event& event) {
  switch (event.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
      if (SDL_Gamepad* gamepad = SDL_OpenGamepad(event.gdevice.which)) gamepads_.push_back(gamepad);
      break;
    case SDL_EVENT_GAMEPAD_REMOVED:
      if (SDL_Gamepad* gamepad = SDL_GetGamepadFromID(event.gdevice.which)) {
        std::erase(gamepads_, gamepad);
        SDL_CloseGamepad(gamepad);
      }
      break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      lastDevice_ = Device::KeyboardMouse;
      break;
    case SDL_EVENT_MOUSE_MOTION:
      mouseMotion_ += glm::vec2(event.motion.xrel, -event.motion.yrel);
      lastDevice_ = Device::KeyboardMouse;
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      wheel_ += event.wheel.y;
      lastDevice_ = Device::KeyboardMouse;
      break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      lastDevice_ = Device::Controller;
      break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      if (std::abs(event.gaxis.value) > kControllerActivity) lastDevice_ = Device::Controller;
      break;
    default:
      break;
  }
}

bool InputDriver::controllerButton(ControllerButton button) const {
  return std::ranges::any_of(gamepads_, [&](SDL_Gamepad* gamepad) { return SDL_GetGamepadButton(gamepad, toSdl(button)); });
}

float InputDriver::trigger(ControllerTrigger trigger) const {
  float value = 0.0f;
  for (SDL_Gamepad* gamepad : gamepads_) value = std::max(value, SDL_GetGamepadAxis(gamepad, toSdl(trigger)) / kAxisMax);
  return value;
}

glm::vec2 InputDriver::stick(ControllerStick stick) const {
  SDL_GamepadAxis xAxis = stick == ControllerStick::Left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX;
  SDL_GamepadAxis yAxis = stick == ControllerStick::Left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY;
  glm::vec2 strongest(0.0f);
  for (SDL_Gamepad* gamepad : gamepads_) {
    // SDL's y axis points down; actions use y pointing up.
    glm::vec2 value(SDL_GetGamepadAxis(gamepad, xAxis) / kAxisMax, -SDL_GetGamepadAxis(gamepad, yAxis) / kAxisMax);
    value = applyDeadZone(value);
    if (glm::length(value) > glm::length(strongest)) strongest = value;
  }
  return strongest;
}

void InputDriver::resolve(Input& input, float seconds) {
  Input::State& state = *input.state_;
  state.lastDevice = lastDevice_;
  const bool* keys = SDL_GetKeyboardState(nullptr);
  float mouseX = 0.0f;
  float mouseY = 0.0f;
  SDL_MouseButtonFlags mouse = SDL_GetMouseState(&mouseX, &mouseY);
  state.pointer.reset();
  int width = 0;
  int height = 0;
  if (SDL_GetMouseFocus() == window_ && SDL_GetWindowSize(window_, &width, &height) && width > 0 && height > 0) {
    glm::vec2 at(mouseX / static_cast<float>(width), mouseY / static_cast<float>(height));
    if (at.x >= 0.0f && at.y >= 0.0f && at.x <= 1.0f && at.y <= 1.0f) state.pointer = at;
  }
  auto key = [&](Key k) { return keys[toSdl(k)] ? 1.0f : 0.0f; };
  auto mouseButton = [&](MouseButton b) { return (mouse & SDL_BUTTON_MASK(toSdl(b))) != 0; };
  auto button = [&](ControllerButton b) { return controllerButton(b) ? 1.0f : 0.0f; };

  for (ButtonActionState& action : state.buttons) {
    bool held = std::ranges::any_of(action.bindings, [&](const ButtonBinding& binding) {
      return std::visit(Overloaded{
                            [&](Key k) { return key(k) > 0.0f; },
                            [&](MouseButton b) { return mouseButton(b); },
                            [&](ControllerButton b) { return controllerButton(b); },
                            [&](ControllerTrigger t) { return trigger(t) > 0.5f; },
                            [&](const ControllerChord& c) { return controllerButton(c.first) && controllerButton(c.second); },
                        },
                        binding);
    });
    if (action.blocked) {
      action.blocked = held;
      held = false;
    }
    action.pressed = held && !action.held;
    action.held = held;
  }

  for (AxisActionState& action : state.axes) {
    action.value = 0.0f;
    for (const AxisBinding& binding : action.bindings) {
      action.value += std::visit(Overloaded{
                                     [&](const KeyPair& b) { return (key(b.positive) - key(b.negative)) * b.perSecond * seconds; },
                                     [&](const ButtonPair& b) { return (button(b.positive) - button(b.negative)) * b.perSecond * seconds; },
                                     [&](const TriggerPair& b) { return (trigger(b.positive) - trigger(b.negative)) * b.perSecond * seconds; },
                                     [&](const MouseWheel& b) { return wheel_ * b.perNotch; },
                                 },
                                 binding);
    }
  }

  for (Axis2DActionState& action : state.axes2D) {
    action.value = glm::vec2(0.0f);
    for (const Axis2DBinding& binding : action.bindings) {
      action.value += std::visit(Overloaded{
                                     [&](const KeyQuad& b) {
                                       glm::vec2 direction(key(b.right) - key(b.left), key(b.up) - key(b.down));
                                       if (glm::length(direction) > 1.0f) direction = glm::normalize(direction);
                                       return direction * b.perSecond * seconds;
                                     },
                                     [&](const Stick& b) { return stick(b.stick) * b.perSecond * seconds; },
                                     [&](const MouseMotion& b) {
                                       bool active = !b.whileHeld || mouseButton(*b.whileHeld);
                                       if (active) wantRelativeMouse_ = true;
                                       return active ? mouseMotion_ * b.perPixel : glm::vec2(0.0f);
                                     },
                                 },
                                 binding);
    }
  }

}

void InputDriver::idle(Input& input) {
  Input::State& state = *input.state_;
  state.lastDevice = lastDevice_;
  state.pointer.reset();
  for (ButtonActionState& action : state.buttons) {
    action.held = action.pressed = false;
    action.blocked = true;
  }
  for (AxisActionState& action : state.axes) action.value = 0.0f;
  for (Axis2DActionState& action : state.axes2D) action.value = glm::vec2(0.0f);
}

void InputDriver::block(Input& input) {
  for (ButtonActionState& action : input.state_->buttons) {
    action.held = action.pressed = false;
    action.blocked = true;
  }
}

void InputDriver::endFrame() {
  if (wantRelativeMouse_ != relativeMouse_) {
    SDL_SetWindowRelativeMouseMode(window_, wantRelativeMouse_);
    relativeMouse_ = wantRelativeMouse_;
  }
  wantRelativeMouse_ = false;
  mouseMotion_ = glm::vec2(0.0f);
  wheel_ = 0.0f;
}

}  // namespace archipelago::input
