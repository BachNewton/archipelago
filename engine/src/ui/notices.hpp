#pragma once

#include <string>
#include <vector>

namespace Rml {
class Context;
class ElementDocument;
}  // namespace Rml

namespace archipelago::ui {

// Short messages in the bottom-left corner: what just reloaded, and anything that failed.
// Messages fade after a few seconds; a failure stays until the next message replaces it.
class Notices {
 public:
  explicit Notices(Rml::Context& context);
  ~Notices();

  void info(std::string text);
  void error(std::string text);
  void update(float seconds);

 private:
  struct Notice {
    std::string text;
    bool error;
    float age = 0.0f;
  };
  void show();

  Rml::ElementDocument* document_ = nullptr;
  std::vector<Notice> notices_;
  bool dirty_ = false;
};

}  // namespace archipelago::ui
