#pragma once

#include <string>

namespace Rml {
class Context;
class Element;
class ElementDocument;
}  // namespace Rml

namespace archipelago::ui {

// One line of the engine's own text in the bottom-right corner, such as a debug view's numbers.
class Caption {
 public:
  explicit Caption(Rml::Context& context);
  ~Caption();
  Caption(const Caption&) = delete;
  Caption& operator=(const Caption&) = delete;

  // Shows the text, or hides the caption when it's empty.
  void set(const std::string& text);

 private:
  Rml::ElementDocument* document_ = nullptr;
  Rml::Element* text_ = nullptr;
  std::string shown_;
};

}  // namespace archipelago::ui
