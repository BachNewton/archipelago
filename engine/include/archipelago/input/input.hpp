#pragma once

#include <glm/vec2.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// Islands never ask about particular keys or buttons. They declare actions ("drop a box",
// "turn the camera") and bind each one to both keyboard and mouse and a controller. The player
// uses whichever they like, switching at any moment.
namespace archipelago::input {

// Keys by their physical position (USB HID usage codes), so a binding stays in the same place
// on every keyboard layout.
enum class Key : std::uint16_t {
  A = 4, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  Enter = 40, Escape = 41, Backspace = 42, Tab = 43, Space = 44,
  LeftBracket = 47, RightBracket = 48,  // [ and ]
  Grave = 53,  // the ~ key, left of 1 on most keyboards
  F1 = 58, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  PageUp = 75, PageDown = 78,
  Right = 79, Left = 80, Down = 81, Up = 82,
  LeftCtrl = 224, LeftShift = 225, LeftAlt = 226,
};

enum class MouseButton : std::uint8_t { Left, Middle, Right };

// Controller buttons by position, so they mean the same on every controller: South is A on an
// Xbox controller and Cross on a PlayStation one.
enum class ControllerButton : std::uint8_t {
  South, East, West, North,
  Back, Start,
  LeftStickPress, RightStickPress,
  LeftShoulder, RightShoulder,
  DpadUp, DpadDown, DpadLeft, DpadRight,
};

enum class ControllerStick : std::uint8_t { Left, Right };
enum class ControllerTrigger : std::uint8_t { Left, Right };

// Which kind of device the player used most recently, for showing matching button hints.
enum class Device : std::uint8_t { KeyboardMouse, Controller };

// Two controller buttons held together.
struct ControllerChord {
  ControllerButton first;
  ControllerButton second;
};

// A button action is held while any of its bindings is held. A trigger counts as held when
// pulled past halfway.
using ButtonBinding = std::variant<Key, MouseButton, ControllerButton, ControllerTrigger, ControllerChord>;

// One-dimensional actions, such as zooming. Each binding reports how far the action moved this
// frame; held keys, buttons and triggers move it at a rate per second.
struct KeyPair {
  Key negative;
  Key positive;
  float perSecond;
};
struct ButtonPair {
  ControllerButton negative;
  ControllerButton positive;
  float perSecond;
};
struct TriggerPair {
  ControllerTrigger negative;
  ControllerTrigger positive;
  float perSecond;
};
struct MouseWheel {
  float perNotch;
};
using AxisBinding = std::variant<KeyPair, ButtonPair, TriggerPair, MouseWheel>;

// Two-dimensional actions, such as turning the camera. x points right and y points up.
struct KeyQuad {
  Key up;
  Key down;
  Key left;
  Key right;
  float perSecond;
};
struct Stick {
  ControllerStick stick;
  float perSecond;
};
// Mouse movement, optionally only while a mouse button is held. While the action takes the mouse
// (always, without a button) the cursor is hidden and the mouse moves freely; it comes back while
// the debug menu is open.
struct MouseMotion {
  float perPixel;
  std::optional<MouseButton> whileHeld;
};
using Axis2DBinding = std::variant<KeyQuad, Stick, MouseMotion>;

struct ButtonAction {
  std::uint32_t index;
};
struct AxisAction {
  std::uint32_t index;
};
struct Axis2DAction {
  std::uint32_t index;
};

class Input {
 public:
  Input();
  ~Input();
  Input(const Input&) = delete;
  Input& operator=(const Input&) = delete;

  ButtonAction addButton(std::string name, std::vector<ButtonBinding> bindings);
  AxisAction addAxis(std::string name, std::vector<AxisBinding> bindings);
  Axis2DAction addAxis2D(std::string name, std::vector<Axis2DBinding> bindings);

  // True only on the frame the action went from released to held.
  bool pressed(ButtonAction action) const;
  bool held(ButtonAction action) const;
  // How far the action moved this frame.
  float value(AxisAction action) const;
  glm::vec2 value(Axis2DAction action) const;

  Device lastDevice() const;
  // Where the mouse cursor is over the window, from (0, 0) at the top left to (1, 1) at the
  // bottom right; nothing when it's outside the window or the window doesn't have the input.
  std::optional<glm::vec2> pointer() const;
  // Removes every action, so they can be declared afresh.
  void clear();

  struct State;

 private:
  friend class InputDriver;
  friend class InputScript;
  std::unique_ptr<State> state_;
};

}  // namespace archipelago::input
