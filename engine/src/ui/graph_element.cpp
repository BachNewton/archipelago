#include "ui/graph_element.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Mesh.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/RenderManager.h>

#include <algorithm>

namespace archipelago::ui {

void GraphElement::set(std::vector<Series> series, float maximum, std::size_t slots, float gap, std::optional<float> line,
                       Rml::Colourb lineColour) {
  series_ = std::move(series);
  maximum_ = std::max(maximum, 1e-6f);
  slots_ = std::max<std::size_t>(slots, 1);
  gap_ = gap;
  line_ = line;
  lineColour_ = lineColour;
  dirty_ = true;
}

void GraphElement::OnRender() {
  Rml::RenderManager* renderManager = GetRenderManager();
  if (!renderManager) return;
  if (dirty_) {
    Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Content);
    float dp = GetContext() ? GetContext()->GetDensityIndependentPixelRatio() : 1.0f;
    float gap = gap_ * dp;
    float slotWidth = size.x / static_cast<float>(slots_);
    float barWidth = std::max(1.0f, slotWidth - gap);
    Rml::Mesh mesh;
    for (const Series& series : series_) {
      std::size_t count = std::min(series.values.size(), slots_);
      std::size_t first = series.values.size() - count;
      for (std::size_t i = 0; i < count; ++i) {
        float height = std::clamp(series.values[first + i] / maximum_, 0.0f, 1.0f) * size.y;
        if (height <= 0.0f) continue;
        float x = static_cast<float>(slots_ - count + i) * slotWidth;
        Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(x, size.y - height), Rml::Vector2f(barWidth, height),
                                         series.colour.ToPremultiplied());
      }
    }
    if (line_) {
      float y = size.y - std::clamp(*line_ / maximum_, 0.0f, 1.0f) * size.y;
      Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0.0f, y), Rml::Vector2f(size.x, std::max(1.0f, dp)),
                                       lineColour_.ToPremultiplied());
    }
    geometry_ = renderManager->MakeGeometry(std::move(mesh));
    dirty_ = false;
  }
  geometry_.Render(GetAbsoluteOffset(Rml::BoxArea::Content));
}

}  // namespace archipelago::ui
