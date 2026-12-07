#pragma once

#include <glm/vec3.hpp>

#include <string>
#include <variant>
#include <vector>

namespace archipelago {

// An island's tuning values: numbers it wants to adjust without touching code, kept in
// islands/<slug>/tuning.toml. Each binds to one of the island's own variables, whose value stays the
// default until the file sets it. In development the file is watched, and saving it changes the
// values in the running island; released builds carry the file inside the app.
//
//   tuning.bind("camera.turn_speed", turnSpeed_);    // [camera] turn_speed = 1.8
//   tuning.bind("floor.color", floorColor_);          // [floor] color = [0.42, 0.42, 0.40]
class Tuning {
 public:
  using Target = std::variant<float*, bool*, glm::vec3*>;
  struct Binding {
    std::string key;  // a dotted path into the file
    Target target;
  };

  void bind(std::string key, float& value) { bindings_.push_back({std::move(key), &value}); }
  void bind(std::string key, bool& value) { bindings_.push_back({std::move(key), &value}); }
  void bind(std::string key, glm::vec3& value) { bindings_.push_back({std::move(key), &value}); }

  const std::vector<Binding>& bindings() const { return bindings_; }
  void clear() { bindings_.clear(); }

 private:
  std::vector<Binding> bindings_;
};

}  // namespace archipelago
