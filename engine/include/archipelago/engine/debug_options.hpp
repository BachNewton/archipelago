#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace archipelago {

// The options an island adds to the debug menu, which opens with ~ (or both stick buttons together
// on a controller) in every island. Each option is one line and points at the island's own variable,
// so the menu changes it directly:
//
//   debug.toggle("Show colliders", showColliders_);
//   debug.slider("Gravity", gravity_, 0.0f, 30.0f, 0.5f);
//   debug.choice("View", view_, {"Lit", "Wireframe"});  // view_ is the chosen one's index
//   debug.button("Rebuild the level", [this] { rebuildRequested_ = true; });
//
// The variables must outlive the island's run.
class DebugOptions {
 public:
  enum class Kind : std::uint8_t { Section, Toggle, Slider, Button, Choice };

  struct Option {
    Kind kind;
    std::string label;
    bool* flag = nullptr;
    float* number = nullptr;
    float min = 0.0f;
    float max = 1.0f;
    float step = 0.1f;
    std::function<void()> action;
    std::vector<std::string> names;  // a choice's, in order
  };

  // Starts a titled group; the options after it belong to it.
  void section(std::string title) { options_.push_back({Kind::Section, std::move(title)}); }
  void toggle(std::string label, bool& value) { options_.push_back({Kind::Toggle, std::move(label), &value}); }
  void slider(std::string label, float& value, float min, float max, float step) {
    options_.push_back({Kind::Slider, std::move(label), nullptr, &value, min, max, step});
  }
  void button(std::string label, std::function<void()> action) {
    options_.push_back({Kind::Button, std::move(label), nullptr, nullptr, 0.0f, 0.0f, 0.0f, std::move(action)});
  }

  // One of a few named choices, stepped through in turn; `value` holds the chosen one's index.
  void choice(std::string label, float& value, std::vector<std::string> names) {
    float last = static_cast<float>(names.empty() ? 0 : names.size() - 1);
    options_.push_back({Kind::Choice, std::move(label), nullptr, &value, 0.0f, last, 1.0f, {}, std::move(names)});
  }

  const std::vector<Option>& options() const { return options_; }
  void clear() { options_.clear(); }

 private:
  std::vector<Option> options_;
};

}  // namespace archipelago
