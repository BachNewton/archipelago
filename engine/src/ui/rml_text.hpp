#pragma once

#include <string>
#include <string_view>

namespace archipelago::ui {

// Text made safe to place inside an RmlUi document.
inline std::string escapeRml(std::string_view text) {
  std::string escaped;
  for (char c : text) {
    switch (c) {
      case '&': escaped += "&amp;"; break;
      case '<': escaped += "&lt;"; break;
      case '>': escaped += "&gt;"; break;
      case '"': escaped += "&quot;"; break;
      default: escaped += c;
    }
  }
  return escaped;
}

}  // namespace archipelago::ui
