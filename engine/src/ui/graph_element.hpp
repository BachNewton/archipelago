#pragma once

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/Geometry.h>

#include <cstddef>
#include <optional>
#include <vector>

namespace archipelago::ui {

// A bar graph, as <graph> in a document. Bars fill the element from the right: the newest
// value is the rightmost bar. Several series draw over each other in order.
class GraphElement final : public Rml::Element {
 public:
  struct Series {
    std::vector<float> values;
    Rml::Colourb colour;
  };

  explicit GraphElement(const Rml::String& tag) : Rml::Element(tag) {}

  // `slots` is how many bars fit across; `gap` is the space between bars, in dp.
  void set(std::vector<Series> series, float maximum, std::size_t slots, float gap = 0.0f,
           std::optional<float> line = std::nullopt, Rml::Colourb lineColour = {});

 protected:
  void OnRender() override;
  void OnResize() override { dirty_ = true; }

 private:
  std::vector<Series> series_;
  float maximum_ = 1.0f;
  std::size_t slots_ = 1;
  float gap_ = 0.0f;
  std::optional<float> line_;
  Rml::Colourb lineColour_;
  Rml::Geometry geometry_;
  bool dirty_ = true;
};

}  // namespace archipelago::ui
