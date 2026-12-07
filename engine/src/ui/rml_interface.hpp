#pragma once

#include <archipelago/ui/interface.hpp>

#include <RmlUi/Core/EventListener.h>

#include <memory>
#include <vector>

namespace Rml {
class Context;
class ElementDocument;
}  // namespace Rml

namespace archipelago::ui {

// The engine's side of the Interface an island or app uses: documents in the engine's RmlUi context.
class RmlInterface final : public Interface {
 public:
  explicit RmlInterface(Rml::Context& context) : context_(context) {}
  ~RmlInterface() override;

  Document& load(std::string_view rml) override;
  void clear();

 private:
  Rml::Context& context_;
  std::vector<std::unique_ptr<Document>> documents_;
};

}  // namespace archipelago::ui
