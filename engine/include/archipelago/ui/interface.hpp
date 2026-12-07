#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace archipelago::ui {

// A page of interface drawn over the island: RmlUi markup (RML, like HTML) with its style sheet
// (RCSS, like CSS). Islands use documents for HUDs; the launcher for its menu. Divs are blocks and
// text uses the engine's font unless the document's style says otherwise.
class Document {
 public:
  virtual ~Document() = default;

  virtual void show() = 0;
  virtual void hide() = 0;
  // Replaces the text of the element with this id.
  virtual void setText(std::string_view id, std::string_view text) = 0;
  // Replaces the contents of the element with this id with markup.
  virtual void setMarkup(std::string_view id, std::string_view rml) = 0;
  virtual void setClass(std::string_view id, std::string_view className, bool on) = 0;
  // The ids of the elements the mouse clicked or moved onto since the previous call: for each
  // event, the nearest element with an id, from the one under the mouse outwards.
  virtual std::vector<std::string> takeClicks() = 0;
  virtual std::vector<std::string> takeHovers() = 0;
};

class Interface {
 public:
  virtual ~Interface() = default;
  // Loads a document, shown. It lasts as long as the island or app.
  virtual Document& load(std::string_view rml) = 0;
  // Makes a PNG, such as one embedded in the program, available to documents by name:
  // <img src="logo"/>. Add images before loading the documents that show them. The bytes must
  // stay valid while the program runs.
  virtual void addImage(std::string name, std::span<const unsigned char> png) = 0;
};

}  // namespace archipelago::ui
