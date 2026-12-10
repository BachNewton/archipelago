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
  // Scrolls the element with this id, one whose style lets it scroll (overflow-y: auto), down by
  // this many dp, or up for a negative number, as far as its contents go.
  virtual void scroll(std::string_view id, float dp) = 0;
  // Scrolls whatever holds the element with this id just far enough to show it whole.
  virtual void scrollIntoView(std::string_view id) = 0;
  // Sets one style property of the element with this id, as its style sheet would: ("left", "40%").
  virtual void setStyle(std::string_view id, std::string_view property, std::string_view value) = 0;
  // The ids of the elements the mouse clicked or moved onto since the previous call: for each
  // event, the nearest element with an id, from the one under the mouse outwards.
  virtual std::vector<std::string> takeClicks() = 0;
  virtual std::vector<std::string> takeHovers() = 0;
  // A slider (<input type="range" min="0" max="24" step="0.1"/>) with this id: its value, and
  // setting it, which doesn't count as a change.
  virtual float value(std::string_view id) = 0;
  virtual void setValue(std::string_view id, float value) = 0;
  // The ids of the sliders the mouse has moved since the previous call.
  virtual std::vector<std::string> takeChanges() = 0;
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
