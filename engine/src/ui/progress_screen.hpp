#pragma once

#include <string>

namespace Rml {
class Context;
class Element;
class ElementDocument;
}  // namespace Rml

namespace archipelago::ui {

// A screen of its own while something must finish before the island starts, such as its
// downloads: a title, a bar filling up, and a line saying how far it has got or what went wrong.
class ProgressScreen {
 public:
  ProgressScreen(Rml::Context& context, const std::string& title);
  ~ProgressScreen();
  ProgressScreen(const ProgressScreen&) = delete;
  ProgressScreen& operator=(const ProgressScreen&) = delete;

  // `share` from 0 to 1; a problem shows in place of the detail, in red.
  void set(float share, const std::string& detail, const std::string& problem);

 private:
  Rml::ElementDocument* document_ = nullptr;
  Rml::Element* fill_ = nullptr;
  Rml::Element* detail_ = nullptr;
  std::string shown_;
};

}  // namespace archipelago::ui
