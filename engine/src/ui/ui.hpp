#pragma once

#include "render/gpu.hpp"
#include "ui/graph_element.hpp"
#include "ui/ui_renderer.hpp"

#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/SystemInterface.h>

#include <SDL3/SDL.h>

#include <memory>

namespace Rml {
class Context;
}

namespace archipelago::ui {

// RmlUi, set up to draw with the engine's renderer: its context, fonts and custom elements.
// One exists at a time.
class Ui {
 public:
  Ui(render::Gpu& gpu, VkFormat colorFormat);
  ~Ui();
  Ui(const Ui&) = delete;
  Ui& operator=(const Ui&) = delete;

  Rml::Context& context() { return *context_; }

  // Sizes the interface to the picture, in pixels, with `dpRatio` pixels per dp.
  void resize(VkExtent2D pixels, float dpRatio);
  // Passes mouse events on; `pixelDensity` turns SDL's window coordinates into pixels.
  void handleMouse(const SDL_Event& event, float pixelDensity);
  void update();
  // Works out what the interface draws at this size in pixels, without drawing it. Returns whether
  // that differs from what render() last drew.
  bool prepare(VkExtent2D size);
  // Draws the interface: what prepare() worked out, if it was called at this size since the last
  // render(), and otherwise what it works out now.
  void render(VkCommandBuffer commands, VkExtent2D size, std::uint64_t frameNumber);
  void reloadShader(std::span<const std::uint32_t> spirv) { renderer_->reloadShader(spirv); }
  void addImage(std::string name, std::span<const unsigned char> png) { renderer_->addImage(std::move(name), png); }

 private:
  class System final : public Rml::SystemInterface {
   public:
    double GetElapsedTime() override;
    // Image sources are names given to addImage, not paths, so they stay as written.
    void JoinPath(Rml::String& translated, const Rml::String&, const Rml::String& path) override { translated = path; }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;
  };

  System system_;
  std::unique_ptr<UiRenderer> renderer_;
  Rml::ElementInstancerGeneric<GraphElement> graphInstancer_;
  Rml::Context* context_ = nullptr;
  bool prepared_ = false;
};

}  // namespace archipelago::ui
