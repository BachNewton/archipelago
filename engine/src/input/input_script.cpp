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

}  // namespace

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
      if (instruction.action == "pointer") continue;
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

  for (; next_ < instructions_.size() && instructions_[next_].time <= time; ++next_) {
    const Instruction& instruction = instructions_[next_];
    const std::vector<std::string>& values = instruction.values;
    if (instruction.action == "pointer") {
      pointer_ = glm::vec2(number(values[0], instruction.line), number(values[1], instruction.line));
      continue;
    }
    Held& held = heldFor(instruction.action);
    if (values[0] == "press" || values[0] == "release") {
      held.button = values[0] == "press";
    } else {
      held.rate = glm::vec2(number(values[0], instruction.line), values.size() > 1 ? number(values[1], instruction.line) : 0.0f);
    }
  }

  state.lastDevice = Device::KeyboardMouse;
  state.pointer = pointer_;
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
