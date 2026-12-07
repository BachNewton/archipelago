#pragma once

#include <archipelago/engine/debug_options.hpp>
#include <archipelago/input/input.hpp>

#include <RmlUi/Core/EventListener.h>

#include <string>
#include <vector>

namespace Rml {
class Context;
class Element;
class ElementDocument;
}  // namespace Rml

namespace archipelago::ui {

// The directions and buttons that drive the menu this frame.
struct MenuInput {
  bool up = false, down = false, left = false, right = false;  // held
  bool select = false;                                          // pressed this frame
  input::Device device = input::Device::KeyboardMouse;
};

// The debug menu: every option in a DebugOptions, shown as a list to move through with the
// keyboard, the mouse or a controller.
class DebugMenu final : public Rml::EventListener {
 public:
  DebugMenu(Rml::Context& context, DebugOptions& options);
  ~DebugMenu() override;

  bool open() const { return open_; }
  void setOpen(bool open);

  // Call every frame while open.
  void update(const MenuInput& input, float seconds);

  void ProcessEvent(Rml::Event& event) override;

 private:
  struct Repeat {
    float held = -1.0f;  // seconds held, or negative when released
    // True on the frame the direction is first held, then repeatedly while it stays held.
    bool fire(bool down, float seconds);
  };

  void select(std::size_t row);
  void move(int direction);
  void adjust(std::size_t index, int direction);
  void activate(std::size_t index);
  void refreshValues();
  std::string valueText(const DebugOptions::Option& option) const;

  DebugOptions& options_;
  Rml::ElementDocument* document_ = nullptr;
  Rml::Element* hint_ = nullptr;
  std::vector<std::size_t> rows_;        // the indices of the options that can be selected
  std::vector<Rml::Element*> rowElements_;
  std::vector<Rml::Element*> valueElements_;  // per option; null for sections and buttons
  std::vector<std::string> shownValues_;
  std::size_t selected_ = 0;
  bool open_ = false;
  input::Device hintDevice_ = input::Device::KeyboardMouse;
  bool hintShown_ = false;
  Repeat up_, down_, left_, right_;
};

}  // namespace archipelago::ui
