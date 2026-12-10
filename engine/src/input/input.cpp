#include "input/input_state.hpp"

#include <string_view>
#include <utility>

namespace archipelago::input {

Input::Input() : state_(std::make_unique<State>()) {}
Input::~Input() = default;

ButtonAction Input::addButton(std::string name, std::vector<ButtonBinding> bindings) {
  state_->buttons.push_back({std::move(name), std::move(bindings)});
  return {static_cast<std::uint32_t>(state_->buttons.size() - 1)};
}

AxisAction Input::addAxis(std::string name, std::vector<AxisBinding> bindings) {
  state_->axes.push_back({std::move(name), std::move(bindings)});
  return {static_cast<std::uint32_t>(state_->axes.size() - 1)};
}

Axis2DAction Input::addAxis2D(std::string name, std::vector<Axis2DBinding> bindings) {
  state_->axes2D.push_back({std::move(name), std::move(bindings)});
  return {static_cast<std::uint32_t>(state_->axes2D.size() - 1)};
}

bool Input::pressed(ButtonAction action) const { return state_->buttons.at(action.index).pressed; }
bool Input::held(ButtonAction action) const { return state_->buttons.at(action.index).held; }
float Input::value(AxisAction action) const { return state_->axes.at(action.index).value; }
glm::vec2 Input::value(Axis2DAction action) const { return state_->axes2D.at(action.index).value; }
Device Input::lastDevice() const { return state_->lastDevice; }
std::optional<glm::vec2> Input::pointer() const { return state_->pointer; }
const Devices& Input::devices() const { return state_->devices; }

void Input::rumble(std::uint32_t controller, float low, float high, float seconds) {
  state_->rumbles.push_back({controller, low, high, seconds});
}

std::string_view name(Key key) {
  static constexpr std::string_view kLetters[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                                  "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};
  static constexpr std::string_view kDigits[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
  static constexpr std::string_view kFunctions[] = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"};
  static constexpr std::string_view kKeypad[] = {"Keypad 1", "Keypad 2", "Keypad 3", "Keypad 4", "Keypad 5",
                                                 "Keypad 6", "Keypad 7", "Keypad 8", "Keypad 9", "Keypad 0"};
  auto code = static_cast<int>(key);
  if (code >= static_cast<int>(Key::A) && code <= static_cast<int>(Key::Z)) return kLetters[code - static_cast<int>(Key::A)];
  if (code >= static_cast<int>(Key::Digit1) && code <= static_cast<int>(Key::Digit0)) return kDigits[code - static_cast<int>(Key::Digit1)];
  if (code >= static_cast<int>(Key::F1) && code <= static_cast<int>(Key::F12)) return kFunctions[code - static_cast<int>(Key::F1)];
  if (code >= static_cast<int>(Key::Keypad1) && code <= static_cast<int>(Key::Keypad0)) return kKeypad[code - static_cast<int>(Key::Keypad1)];
  switch (key) {
    case Key::Enter: return "Enter";
    case Key::Escape: return "Escape";
    case Key::Backspace: return "Backspace";
    case Key::Tab: return "Tab";
    case Key::Space: return "Space";
    case Key::Minus: return "-";
    case Key::Equals: return "=";
    case Key::LeftBracket: return "[";
    case Key::RightBracket: return "]";
    case Key::Backslash: return "\\";
    case Key::Semicolon: return ";";
    case Key::Apostrophe: return "'";
    case Key::Grave: return "`";
    case Key::Comma: return ",";
    case Key::Period: return ".";
    case Key::Slash: return "/";
    case Key::CapsLock: return "Caps Lock";
    case Key::PrintScreen: return "Print Screen";
    case Key::ScrollLock: return "Scroll Lock";
    case Key::Pause: return "Pause";
    case Key::Insert: return "Insert";
    case Key::Home: return "Home";
    case Key::PageUp: return "Page Up";
    case Key::Delete: return "Delete";
    case Key::End: return "End";
    case Key::PageDown: return "Page Down";
    case Key::Right: return "Right";
    case Key::Left: return "Left";
    case Key::Down: return "Down";
    case Key::Up: return "Up";
    case Key::NumLock: return "Num Lock";
    case Key::KeypadDivide: return "Keypad /";
    case Key::KeypadMultiply: return "Keypad *";
    case Key::KeypadMinus: return "Keypad -";
    case Key::KeypadPlus: return "Keypad +";
    case Key::KeypadEnter: return "Keypad Enter";
    case Key::KeypadPeriod: return "Keypad .";
    case Key::Menu: return "Menu";
    case Key::LeftCtrl: return "Left Ctrl";
    case Key::LeftShift: return "Left Shift";
    case Key::LeftAlt: return "Left Alt";
    case Key::LeftSystem: return "Left System";
    case Key::RightCtrl: return "Right Ctrl";
    case Key::RightShift: return "Right Shift";
    case Key::RightAlt: return "Right Alt";
    case Key::RightSystem: return "Right System";
    default: return "";
  }
}

void Input::clear() {
  state_->buttons.clear();
  state_->axes.clear();
  state_->axes2D.clear();
}

}  // namespace archipelago::input
