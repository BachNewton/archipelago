#pragma once

#include <archipelago/input/input.hpp>

#include <string>
#include <vector>

namespace archipelago::input {

struct ButtonActionState {
  std::string name;
  std::vector<ButtonBinding> bindings;
  bool held = false;
  bool pressed = false;
  // Held from before something else had the input: ignored until released, so it can't
  // count as a fresh press.
  bool blocked = false;
};

struct AxisActionState {
  std::string name;
  std::vector<AxisBinding> bindings;
  float value = 0.0f;
};

struct Axis2DActionState {
  std::string name;
  std::vector<Axis2DBinding> bindings;
  glm::vec2 value{0.0f};
};

struct Input::State {
  std::vector<ButtonActionState> buttons;
  std::vector<AxisActionState> axes;
  std::vector<Axis2DActionState> axes2D;
  Device lastDevice = Device::KeyboardMouse;
  std::optional<glm::vec2> pointer;
  Devices devices;
  // Asked for since the last frame was resolved.
  struct Rumble {
    std::uint32_t controller;
    float low, high, seconds;
  };
  std::vector<Rumble> rumbles;
};

}  // namespace archipelago::input
