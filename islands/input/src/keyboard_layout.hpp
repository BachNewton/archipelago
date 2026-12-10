#pragma once

#include <archipelago/input/input.hpp>

#include <array>

namespace archipelago::input_tester {

// A key as drawn: where it sits on a full-size US keyboard, in key widths from the top left of
// the Escape key, and what it shows.
struct KeyCap {
  input::Key key;
  const char* label;
  float x, y;
  float width = 1.0f;
  float height = 1.0f;
};

// The drawn keyboard's size, in key widths.
inline constexpr float kKeyboardWidth = 23.0f;
inline constexpr float kKeyboardHeight = 6.5f;

inline constexpr auto kKeyboard = [] {
  using input::Key;
  return std::array{
      // The function row.
      KeyCap{Key::Escape, "Esc", 0, 0},
      KeyCap{Key::F1, "F1", 2, 0}, KeyCap{Key::F2, "F2", 3, 0}, KeyCap{Key::F3, "F3", 4, 0}, KeyCap{Key::F4, "F4", 5, 0},
      KeyCap{Key::F5, "F5", 6.5f, 0}, KeyCap{Key::F6, "F6", 7.5f, 0}, KeyCap{Key::F7, "F7", 8.5f, 0}, KeyCap{Key::F8, "F8", 9.5f, 0},
      KeyCap{Key::F9, "F9", 11, 0}, KeyCap{Key::F10, "F10", 12, 0}, KeyCap{Key::F11, "F11", 13, 0}, KeyCap{Key::F12, "F12", 14, 0},
      KeyCap{Key::PrintScreen, "PrtSc", 15.5f, 0}, KeyCap{Key::ScrollLock, "ScrLk", 16.5f, 0}, KeyCap{Key::Pause, "Pause", 17.5f, 0},

      // The number row.
      KeyCap{Key::Grave, "`", 0, 1.5f},
      KeyCap{Key::Digit1, "1", 1, 1.5f}, KeyCap{Key::Digit2, "2", 2, 1.5f}, KeyCap{Key::Digit3, "3", 3, 1.5f},
      KeyCap{Key::Digit4, "4", 4, 1.5f}, KeyCap{Key::Digit5, "5", 5, 1.5f}, KeyCap{Key::Digit6, "6", 6, 1.5f},
      KeyCap{Key::Digit7, "7", 7, 1.5f}, KeyCap{Key::Digit8, "8", 8, 1.5f}, KeyCap{Key::Digit9, "9", 9, 1.5f},
      KeyCap{Key::Digit0, "0", 10, 1.5f}, KeyCap{Key::Minus, "-", 11, 1.5f}, KeyCap{Key::Equals, "=", 12, 1.5f},
      KeyCap{Key::Backspace, "Backspace", 13, 1.5f, 2},
      KeyCap{Key::Insert, "Ins", 15.5f, 1.5f}, KeyCap{Key::Home, "Home", 16.5f, 1.5f}, KeyCap{Key::PageUp, "PgUp", 17.5f, 1.5f},
      KeyCap{Key::NumLock, "Num", 19, 1.5f}, KeyCap{Key::KeypadDivide, "/", 20, 1.5f},
      KeyCap{Key::KeypadMultiply, "*", 21, 1.5f}, KeyCap{Key::KeypadMinus, "-", 22, 1.5f},

      // The top letter row.
      KeyCap{Key::Tab, "Tab", 0, 2.5f, 1.5f},
      KeyCap{Key::Q, "Q", 1.5f, 2.5f}, KeyCap{Key::W, "W", 2.5f, 2.5f}, KeyCap{Key::E, "E", 3.5f, 2.5f},
      KeyCap{Key::R, "R", 4.5f, 2.5f}, KeyCap{Key::T, "T", 5.5f, 2.5f}, KeyCap{Key::Y, "Y", 6.5f, 2.5f},
      KeyCap{Key::U, "U", 7.5f, 2.5f}, KeyCap{Key::I, "I", 8.5f, 2.5f}, KeyCap{Key::O, "O", 9.5f, 2.5f},
      KeyCap{Key::P, "P", 10.5f, 2.5f}, KeyCap{Key::LeftBracket, "[", 11.5f, 2.5f}, KeyCap{Key::RightBracket, "]", 12.5f, 2.5f},
      KeyCap{Key::Backslash, "\\", 13.5f, 2.5f, 1.5f},
      KeyCap{Key::Delete, "Del", 15.5f, 2.5f}, KeyCap{Key::End, "End", 16.5f, 2.5f}, KeyCap{Key::PageDown, "PgDn", 17.5f, 2.5f},
      KeyCap{Key::Keypad7, "7", 19, 2.5f}, KeyCap{Key::Keypad8, "8", 20, 2.5f}, KeyCap{Key::Keypad9, "9", 21, 2.5f},
      KeyCap{Key::KeypadPlus, "+", 22, 2.5f, 1, 2},

      // The home row.
      KeyCap{Key::CapsLock, "Caps", 0, 3.5f, 1.75f},
      KeyCap{Key::A, "A", 1.75f, 3.5f}, KeyCap{Key::S, "S", 2.75f, 3.5f}, KeyCap{Key::D, "D", 3.75f, 3.5f},
      KeyCap{Key::F, "F", 4.75f, 3.5f}, KeyCap{Key::G, "G", 5.75f, 3.5f}, KeyCap{Key::H, "H", 6.75f, 3.5f},
      KeyCap{Key::J, "J", 7.75f, 3.5f}, KeyCap{Key::K, "K", 8.75f, 3.5f}, KeyCap{Key::L, "L", 9.75f, 3.5f},
      KeyCap{Key::Semicolon, ";", 10.75f, 3.5f}, KeyCap{Key::Apostrophe, "'", 11.75f, 3.5f},
      KeyCap{Key::Enter, "Enter", 12.75f, 3.5f, 2.25f},
      KeyCap{Key::Keypad4, "4", 19, 3.5f}, KeyCap{Key::Keypad5, "5", 20, 3.5f}, KeyCap{Key::Keypad6, "6", 21, 3.5f},

      // The bottom letter row.
      KeyCap{Key::LeftShift, "Shift", 0, 4.5f, 2.25f},
      KeyCap{Key::Z, "Z", 2.25f, 4.5f}, KeyCap{Key::X, "X", 3.25f, 4.5f}, KeyCap{Key::C, "C", 4.25f, 4.5f},
      KeyCap{Key::V, "V", 5.25f, 4.5f}, KeyCap{Key::B, "B", 6.25f, 4.5f}, KeyCap{Key::N, "N", 7.25f, 4.5f},
      KeyCap{Key::M, "M", 8.25f, 4.5f}, KeyCap{Key::Comma, ",", 9.25f, 4.5f}, KeyCap{Key::Period, ".", 10.25f, 4.5f},
      KeyCap{Key::Slash, "/", 11.25f, 4.5f},
      KeyCap{Key::RightShift, "Shift", 12.25f, 4.5f, 2.75f},
      KeyCap{Key::Up, "↑", 16.5f, 4.5f},
      KeyCap{Key::Keypad1, "1", 19, 4.5f}, KeyCap{Key::Keypad2, "2", 20, 4.5f}, KeyCap{Key::Keypad3, "3", 21, 4.5f},
      KeyCap{Key::KeypadEnter, "Ent", 22, 4.5f, 1, 2},

      // The space bar row.
      KeyCap{Key::LeftCtrl, "Ctrl", 0, 5.5f, 1.25f}, KeyCap{Key::LeftSystem, "⊞", 1.25f, 5.5f, 1.25f},
      KeyCap{Key::LeftAlt, "Alt", 2.5f, 5.5f, 1.25f}, KeyCap{Key::Space, "Space", 3.75f, 5.5f, 6.25f},
      KeyCap{Key::RightAlt, "Alt", 10, 5.5f, 1.25f}, KeyCap{Key::RightSystem, "⊞", 11.25f, 5.5f, 1.25f},
      KeyCap{Key::Menu, "Menu", 12.5f, 5.5f, 1.25f}, KeyCap{Key::RightCtrl, "Ctrl", 13.75f, 5.5f, 1.25f},
      KeyCap{Key::Left, "←", 15.5f, 5.5f}, KeyCap{Key::Down, "↓", 16.5f, 5.5f}, KeyCap{Key::Right, "→", 17.5f, 5.5f},
      KeyCap{Key::Keypad0, "0", 19, 5.5f, 2}, KeyCap{Key::KeypadPeriod, ".", 21, 5.5f},
  };
}();

}  // namespace archipelago::input_tester
