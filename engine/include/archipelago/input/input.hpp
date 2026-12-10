#pragma once

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Islands never ask about particular keys or buttons. They declare actions ("drop a box",
// "turn the camera") and bind each one to both keyboard and mouse and a controller. The player
// uses whichever they like, switching at any moment. Only a tool that shows the devices
// themselves, such as an input tester, reads them key by key (Input::devices).
namespace archipelago::input {

// Keys by their physical position (USB HID usage codes), so a binding stays in the same place
// on every keyboard layout. Each is named for what it shows on a US keyboard.
enum class Key : std::uint16_t {
  A = 4, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  Digit1 = 30, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9, Digit0,
  Enter = 40, Escape = 41, Backspace = 42, Tab = 43, Space = 44,
  Minus = 45, Equals = 46,
  LeftBracket = 47, RightBracket = 48,  // [ and ]
  Backslash = 49,
  Semicolon = 51, Apostrophe = 52,
  Grave = 53,  // the ~ key, left of 1 on most keyboards
  Comma = 54, Period = 55, Slash = 56,
  CapsLock = 57,
  F1 = 58, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  PrintScreen = 70, ScrollLock = 71, Pause = 72,
  Insert = 73, Home = 74, PageUp = 75, Delete = 76, End = 77, PageDown = 78,
  Right = 79, Left = 80, Down = 81, Up = 82,
  NumLock = 83, KeypadDivide = 84, KeypadMultiply = 85, KeypadMinus = 86, KeypadPlus = 87, KeypadEnter = 88,
  Keypad1 = 89, Keypad2, Keypad3, Keypad4, Keypad5, Keypad6, Keypad7, Keypad8, Keypad9, Keypad0,
  KeypadPeriod = 99,
  Menu = 101,  // the context menu key, left of the right Ctrl
  LeftCtrl = 224, LeftShift = 225, LeftAlt = 226,
  LeftSystem = 227,  // the Windows key, or Command on a Mac
  RightCtrl = 228, RightShift = 229, RightAlt = 230, RightSystem = 231,
};

// A key's name, as on a US keyboard: "A", "1", "Left Shift", "Keypad 7"; "" for a code without one.
std::string_view name(Key key);

// Back and Forward are the side buttons some mice have.
enum class MouseButton : std::uint8_t { Left, Middle, Right, Back, Forward };

// Controller buttons by position, so they mean the same on every controller: South is A on an
// Xbox controller and Cross on a PlayStation one.
enum class ControllerButton : std::uint8_t {
  South, East, West, North,
  Back, Start,
  LeftStickPress, RightStickPress,
  LeftShoulder, RightShoulder,
  DpadUp, DpadDown, DpadLeft, DpadRight,
  Guide,     // the Xbox or PlayStation button in the middle
  Misc,      // Share on an Xbox Series controller, the microphone on a PlayStation 5 one, Capture on a Switch one
  Touchpad,  // pressing a PlayStation controller's touchpad
};

enum class ControllerStick : std::uint8_t { Left, Right };
enum class ControllerTrigger : std::uint8_t { Left, Right };

// How far a stick moves before actions see it, as a share of its full reach. Past it, actions
// rescale so the stick still reaches 1.
inline constexpr float kStickDeadZone = 0.15f;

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

// The devices themselves, key by key and button by button, as they stand this frame. Islands use
// actions; this is for a tool that shows the devices, such as an input tester.
struct Controller {
  std::uint32_t id = 0;  // the same while it stays connected
  std::string name;      // as it names itself, such as "Xbox Series X Controller"
  std::string type;      // its family, such as "Xbox One", "PlayStation 5" or "Switch Pro"; "Other" if unknown
  // What its South, East, West and North buttons are labeled: A, B, X and Y on an Xbox
  // controller; Cross, Circle, Square and Triangle on a PlayStation one; empty when unknown.
  std::array<std::string, 4> faceLabels;
  bool canRumble = false;
  std::vector<ControllerButton> held;
  // The sticks' raw positions, before the dead zone: -1 to 1, x right and y up.
  glm::vec2 leftStick{0.0f};
  glm::vec2 rightStick{0.0f};
  float leftTrigger = 0.0f;  // from 0 released to 1 pulled all the way
  float rightTrigger = 0.0f;

  bool isHeld(ControllerButton button) const { return std::ranges::find(held, button) != held.end(); }
};

struct Devices {
  std::vector<Key> keysHeld;
  std::vector<Key> keysPressed;  // went down this frame, in order
  std::vector<MouseButton> mouseHeld;
  glm::vec2 mouseMotion{0.0f};          // pixels moved this frame: x right and y down, as the window counts them
  glm::vec2 wheel{0.0f};                // notches turned this frame: y away from the player, x to the right
  std::vector<Controller> controllers;  // in the order they connected

  bool isHeld(Key key) const { return std::ranges::find(keysHeld, key) != keysHeld.end(); }
  bool isHeld(MouseButton button) const { return std::ranges::find(mouseHeld, button) != mouseHeld.end(); }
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
  // The devices themselves, for a tool that shows them; nothing held and no controllers while
  // the island doesn't have the input.
  const Devices& devices() const;
  // Shakes a controller (`Controller::id`), its low and high frequency motors each from 0 to 1,
  // for this long. Does nothing on a controller that can't.
  void rumble(std::uint32_t controller, float low, float high, float seconds);
  // Removes every action, so they can be declared afresh.
  void clear();

  struct State;

 private:
  friend class InputDriver;
  friend class InputScript;
  std::unique_ptr<State> state_;
};

}  // namespace archipelago::input
