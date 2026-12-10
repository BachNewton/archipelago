#include "input/input_driver.hpp"

#include "input/input_state.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace archipelago::input {
namespace {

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
    case MouseButton::Back: return SDL_BUTTON_X1;
    case MouseButton::Forward: return SDL_BUTTON_X2;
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
    case ControllerButton::Guide: return SDL_GAMEPAD_BUTTON_GUIDE;
    case ControllerButton::Misc: return SDL_GAMEPAD_BUTTON_MISC1;
    case ControllerButton::Touchpad: return SDL_GAMEPAD_BUTTON_TOUCHPAD;
  }
  return SDL_GAMEPAD_BUTTON_INVALID;
}

constexpr ControllerButton kControllerButtons[] = {
    ControllerButton::South,          ControllerButton::East,           ControllerButton::West,         ControllerButton::North,
    ControllerButton::Back,           ControllerButton::Start,          ControllerButton::LeftStickPress, ControllerButton::RightStickPress,
    ControllerButton::LeftShoulder,   ControllerButton::RightShoulder,  ControllerButton::DpadUp,       ControllerButton::DpadDown,
    ControllerButton::DpadLeft,       ControllerButton::DpadRight,      ControllerButton::Guide,        ControllerButton::Misc,
    ControllerButton::Touchpad,
};

constexpr MouseButton kMouseButtons[] = {MouseButton::Left, MouseButton::Middle, MouseButton::Right, MouseButton::Back,
                                         MouseButton::Forward};

std::string typeName(SDL_GamepadType type) {
  switch (type) {
    case SDL_GAMEPAD_TYPE_XBOX360: return "Xbox 360";
    case SDL_GAMEPAD_TYPE_XBOXONE: return "Xbox One";
    case SDL_GAMEPAD_TYPE_PS3: return "PlayStation 3";
    case SDL_GAMEPAD_TYPE_PS4: return "PlayStation 4";
    case SDL_GAMEPAD_TYPE_PS5: return "PlayStation 5";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: return "Switch Pro";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT: return "Left Joy-Con";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: return "Right Joy-Con";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "Joy-Con pair";
    default: return "Other";
  }
}

std::string labelName(SDL_GamepadButtonLabel label) {
  switch (label) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
    default: return "";
  }
}

// -1 to 1; SDL's axes reach one step further negative than positive.
float axis(SDL_Gamepad* gamepad, SDL_GamepadAxis axis) { return std::max(-1.0f, SDL_GetGamepadAxis(gamepad, axis) / kAxisMax); }

Controller describe(SDL_Gamepad* gamepad) {
  Controller controller;
  controller.id = SDL_GetGamepadID(gamepad);
  const char* name = SDL_GetGamepadName(gamepad);
  controller.name = name ? name : "Controller";
  controller.type = typeName(SDL_GetGamepadType(gamepad));
  SDL_GamepadButton faces[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
  for (int i = 0; i < 4; ++i) controller.faceLabels[i] = labelName(SDL_GetGamepadButtonLabel(gamepad, faces[i]));
  controller.canRumble = SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
  for (ControllerButton button : kControllerButtons) {
    if (SDL_GetGamepadButton(gamepad, toSdl(button))) controller.held.push_back(button);
  }
  // SDL's y axis points down; y here points up.
  controller.leftStick = {axis(gamepad, SDL_GAMEPAD_AXIS_LEFTX), -axis(gamepad, SDL_GAMEPAD_AXIS_LEFTY)};
  controller.rightStick = {axis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX), -axis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY)};
  controller.leftTrigger = std::max(0.0f, axis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
  controller.rightTrigger = std::max(0.0f, axis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
  return controller;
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
      if (!event.key.repeat) keysPressed_.push_back(static_cast<Key>(event.key.scancode));
      lastDevice_ = Device::KeyboardMouse;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      lastDevice_ = Device::KeyboardMouse;
      break;
    case SDL_EVENT_MOUSE_MOTION:
      mouseMotion_ += glm::vec2(event.motion.xrel, -event.motion.yrel);
      lastDevice_ = Device::KeyboardMouse;
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      wheel_ += event.wheel.y;
      wheelAcross_ += event.wheel.x;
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

  Devices& devices = state.devices;
  devices.keysHeld.clear();
  int keyCount = 0;
  SDL_GetKeyboardState(&keyCount);
  for (int code = 0; code < keyCount; ++code) {
    if (keys[code]) devices.keysHeld.push_back(static_cast<Key>(code));
  }
  devices.keysPressed = keysPressed_;
  devices.mouseHeld.clear();
  for (MouseButton b : kMouseButtons) {
    if (mouseButton(b)) devices.mouseHeld.push_back(b);
  }
  devices.mouseMotion = glm::vec2(mouseMotion_.x, -mouseMotion_.y);
  devices.wheel = glm::vec2(wheelAcross_, wheel_);
  devices.controllers.clear();
  for (SDL_Gamepad* gamepad : gamepads_) devices.controllers.push_back(describe(gamepad));
  for (const Input::State::Rumble& rumble : state.rumbles) {
    if (SDL_Gamepad* gamepad = SDL_GetGamepadFromID(rumble.controller)) {
      auto strength = [](float share) { return static_cast<Uint16>(std::clamp(share, 0.0f, 1.0f) * 65535.0f); };
      SDL_RumbleGamepad(gamepad, strength(rumble.low), strength(rumble.high), static_cast<Uint32>(std::max(0.0f, rumble.seconds) * 1000.0f));
    }
  }
  state.rumbles.clear();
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
  state.devices = {};
  state.rumbles.clear();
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
  wheelAcross_ = 0.0f;
  keysPressed_.clear();
}

}  // namespace archipelago::input
