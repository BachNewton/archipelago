#include "input/input_script.hpp"

#include "input/input_state.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace archipelago::input {
namespace {

float number(std::string_view text, int line) {
  float value = 0.0f;
  auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size()) {
    throw std::runtime_error("Input script line " + std::to_string(line) + ": \"" + std::string(text) + "\" isn't a number");
  }
  return value;
}

// The words that start a line about the devices themselves.
constexpr std::string_view kDeviceWords[] = {"key", "mouse", "wheel", "controller", "button", "stick", "trigger"};

[[noreturn]] void fail(int line, const std::string& problem) {
  throw std::runtime_error("Input script line " + std::to_string(line) + ": " + problem);
}

// "press" or "release".
bool pressing(const std::vector<std::string>& values, int line) {
  if (values.size() != 2 || (values[1] != "press" && values[1] != "release")) fail(line, "needs a name, then press or release");
  return values[1] == "press";
}

Key keyNamed(std::string_view text, int line) {
  for (int code = 0; code < 256; ++code) {
    std::string spaceless;
    for (char c : name(static_cast<Key>(code))) {
      if (c != ' ') spaceless += c;
    }
    if (!spaceless.empty() && spaceless == text) return static_cast<Key>(code);
  }
  fail(line, "there's no key called " + std::string(text));
}

MouseButton mouseButtonNamed(std::string_view text, int line) {
  constexpr std::pair<std::string_view, MouseButton> kNames[] = {{"Left", MouseButton::Left},
                                                                 {"Middle", MouseButton::Middle},
                                                                 {"Right", MouseButton::Right},
                                                                 {"Back", MouseButton::Back},
                                                                 {"Forward", MouseButton::Forward}};
  for (auto [named, button] : kNames) {
    if (named == text) return button;
  }
  fail(line, "there's no mouse button called " + std::string(text));
}

ControllerButton controllerButtonNamed(std::string_view text, int line) {
  constexpr std::pair<std::string_view, ControllerButton> kNames[] = {
      {"South", ControllerButton::South},       {"East", ControllerButton::East},
      {"West", ControllerButton::West},         {"North", ControllerButton::North},
      {"Back", ControllerButton::Back},         {"Start", ControllerButton::Start},
      {"LeftStickPress", ControllerButton::LeftStickPress}, {"RightStickPress", ControllerButton::RightStickPress},
      {"LeftShoulder", ControllerButton::LeftShoulder},     {"RightShoulder", ControllerButton::RightShoulder},
      {"DpadUp", ControllerButton::DpadUp},     {"DpadDown", ControllerButton::DpadDown},
      {"DpadLeft", ControllerButton::DpadLeft}, {"DpadRight", ControllerButton::DpadRight},
      {"Guide", ControllerButton::Guide},       {"Misc", ControllerButton::Misc},
      {"Touchpad", ControllerButton::Touchpad},
  };
  for (auto [named, button] : kNames) {
    if (named == text) return button;
  }
  fail(line, "there's no controller button called " + std::string(text));
}

// Puts `item` in `items` or takes it out.
template <class T>
void setHeld(std::vector<T>& items, T item, bool held) {
  std::erase(items, item);
  if (held) items.push_back(item);
}

}  // namespace

bool InputScript::applyToDevices(const Instruction& instruction) {
  const std::string& what = instruction.action;
  const std::vector<std::string>& values = instruction.values;
  int line = instruction.line;
  if (what == "key") {
    Key key = keyNamed(values[0], line);
    bool press = pressing(values, line);
    if (press && !devices_.isHeld(key)) devices_.keysPressed.push_back(key);
    setHeld(devices_.keysHeld, key, press);
  } else if (what == "mouse") {
    setHeld(devices_.mouseHeld, mouseButtonNamed(values[0], line), pressing(values, line));
  } else if (what == "wheel") {
    if (values.size() != 2) fail(line, "wheel takes notches across and away");
    devices_.wheel += glm::vec2(number(values[0], line), number(values[1], line));
  } else if (what == "controller") {
    if (values.size() != 1 || (values[0] != "connect" && values[0] != "disconnect")) fail(line, "controller takes connect or disconnect");
    controllerConnected_ = values[0] == "connect";
    devices_.controllers.clear();
    if (controllerConnected_) {
      devices_.controllers.push_back(
          {.id = 1, .name = "Scripted controller", .type = "Xbox One", .faceLabels = {"A", "B", "X", "Y"}, .canRumble = true});
    }
  } else if (what == "button" || what == "stick" || what == "trigger") {
    Controller scratch;
    Controller& controller = devices_.controllers.empty() ? scratch : devices_.controllers.front();
    if (what == "button") {
      setHeld(controller.held, controllerButtonNamed(values[0], line), pressing(values, line));
    } else if (what == "stick") {
      if (values.size() != 3 || (values[0] != "Left" && values[0] != "Right")) fail(line, "stick takes Left or Right, then x and y");
      (values[0] == "Left" ? controller.leftStick : controller.rightStick) = glm::vec2(number(values[1], line), number(values[2], line));
    } else {
      if (values.size() != 2 || (values[0] != "Left" && values[0] != "Right")) fail(line, "trigger takes Left or Right, then how far");
      (values[0] == "Left" ? controller.leftTrigger : controller.rightTrigger) = number(values[1], line);
    }
  } else {
    return false;
  }
  return true;
}

InputScript InputScript::read(const std::filesystem::path& path) {
  std::ifstream file(path);
  if (!file) throw std::runtime_error("Couldn't read the input script " + path.string());
  InputScript script;
  std::string text;
  for (int line = 1; std::getline(file, text); ++line) {
    if (std::size_t comment = text.find('#'); comment != std::string::npos) text.resize(comment);
    std::istringstream words(text);
    std::vector<std::string> parts;
    for (std::string word; words >> word;) parts.push_back(word);
    if (parts.empty()) continue;
    if (parts.size() < 3) {
      throw std::runtime_error("Input script line " + std::to_string(line) + ": needs a time, an action and what it does");
    }
    Instruction instruction{number(parts[0], line), parts[1], {parts.begin() + 2, parts.end()}, line};
    if (instruction.action == "pointer" && instruction.values.size() != 2) {
      throw std::runtime_error("Input script line " + std::to_string(line) + ": pointer takes x and y");
    }
    script.instructions_.push_back(std::move(instruction));
  }
  std::ranges::stable_sort(script.instructions_, {}, &Instruction::time);
  // Lines about the devices are checked now, played through once on a copy.
  InputScript check;
  for (const Instruction& instruction : script.instructions_) check.applyToDevices(instruction);
  return script;
}

void InputScript::apply(Input& input, double time, float seconds) {
  Input::State& state = *input.state_;
  auto heldFor = [&](const std::string& action) -> Held& {
    auto found = std::ranges::find(held_, action, &Held::action);
    if (found != held_.end()) return *found;
    return held_.emplace_back(Held{action});
  };

  if (!checked_) {
    // Every name must be one of the island's actions, so a typo fails loudly instead of doing nothing.
    checked_ = true;
    for (const Instruction& instruction : instructions_) {
      if (instruction.action == "pointer" || std::ranges::find(kDeviceWords, instruction.action) != std::end(kDeviceWords)) continue;
      auto named = [&](const auto& actions) {
        return std::ranges::any_of(actions, [&](const auto& action) { return action.name == instruction.action; });
      };
      bool known = named(state.buttons) || named(state.axes) || named(state.axes2D);
      if (!known) {
        throw std::runtime_error("Input script line " + std::to_string(instruction.line) + ": the island has no action called " +
                                 instruction.action);
      }
    }
  }

  // What happened only on the previous frame is over.
  devices_.keysPressed.clear();
  devices_.wheel = glm::vec2(0.0f);
  for (; next_ < instructions_.size() && instructions_[next_].time <= time; ++next_) {
    const Instruction& instruction = instructions_[next_];
    const std::vector<std::string>& values = instruction.values;
    if (instruction.action == "pointer") {
      pointer_ = glm::vec2(number(values[0], instruction.line), number(values[1], instruction.line));
      continue;
    }
    if (applyToDevices(instruction)) continue;
    Held& held = heldFor(instruction.action);
    if (values[0] == "press" || values[0] == "release") {
      held.button = values[0] == "press";
    } else {
      held.rate = glm::vec2(number(values[0], instruction.line), values.size() > 1 ? number(values[1], instruction.line) : 0.0f);
    }
  }

  state.lastDevice = Device::KeyboardMouse;
  state.pointer = pointer_;
  state.devices = devices_;
  state.rumbles.clear();
  for (ButtonActionState& action : state.buttons) {
    auto found = std::ranges::find(held_, action.name, &Held::action);
    bool held = found != held_.end() && found->button;
    action.pressed = held && !action.held;
    action.held = held;
  }
  for (AxisActionState& action : state.axes) {
    auto found = std::ranges::find(held_, action.name, &Held::action);
    action.value = found != held_.end() ? found->rate.x * seconds : 0.0f;
  }
  for (Axis2DActionState& action : state.axes2D) {
    auto found = std::ranges::find(held_, action.name, &Held::action);
    action.value = found != held_.end() ? found->rate * seconds : glm::vec2(0.0f);
  }
}

}  // namespace archipelago::input
