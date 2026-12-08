#include "input/input_state.hpp"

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

void Input::clear() {
  state_->buttons.clear();
  state_->axes.clear();
  state_->axes2D.clear();
}

}  // namespace archipelago::input
