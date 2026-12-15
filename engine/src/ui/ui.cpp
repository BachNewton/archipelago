#include "ui/ui.hpp"

#include <archipelago/core/log.hpp>

#include <RmlUi/Core.h>

#include <chrono>

namespace archipelago::fonts {
extern const unsigned char JetBrainsMono_Regular_ttf[];
extern const std::size_t JetBrainsMono_Regular_ttf_size;
extern const unsigned char JetBrainsMono_Bold_ttf[];
extern const std::size_t JetBrainsMono_Bold_ttf_size;
}  // namespace archipelago::fonts

namespace archipelago::ui {

double Ui::System::GetElapsedTime() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

bool Ui::System::LogMessage(Rml::Log::Type type, const Rml::String& message) {
  if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
    log::error("UI: {}", message);
  } else if (type == Rml::Log::LT_WARNING) {
    log::warn("UI: {}", message);
  }
  return true;
}

Ui::Ui(render::Gpu& gpu, VkFormat colorFormat) : renderer_(std::make_unique<UiRenderer>(gpu, colorFormat)) {
  Rml::SetSystemInterface(&system_);
  Rml::SetRenderInterface(renderer_.get());
  Rml::Initialise();
  Rml::Factory::RegisterElementInstancer("graph", &graphInstancer_);
  Rml::LoadFontFace({fonts::JetBrainsMono_Regular_ttf, fonts::JetBrainsMono_Regular_ttf_size}, "JetBrains Mono",
                    Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal);
  Rml::LoadFontFace({fonts::JetBrainsMono_Bold_ttf, fonts::JetBrainsMono_Bold_ttf_size}, "JetBrains Mono",
                    Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Bold);
  context_ = Rml::CreateContext("main", {1, 1});
}

Ui::~Ui() {
  Rml::Shutdown();  // releases every geometry and texture through the renderer, which outlives it
}

void Ui::resize(VkExtent2D pixels, float dpRatio) {
  context_->SetDimensions({static_cast<int>(pixels.width), static_cast<int>(pixels.height)});
  context_->SetDensityIndependentPixelRatio(dpRatio);
}

void Ui::handleMouse(const SDL_Event& event, float pixelDensity) {
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
      context_->ProcessMouseMove(static_cast<int>(event.motion.x * pixelDensity), static_cast<int>(event.motion.y * pixelDensity), 0);
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      context_->ProcessMouseButtonDown(event.button.button == SDL_BUTTON_LEFT ? 0 : event.button.button == SDL_BUTTON_RIGHT ? 1 : 2, 0);
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      context_->ProcessMouseButtonUp(event.button.button == SDL_BUTTON_LEFT ? 0 : event.button.button == SDL_BUTTON_RIGHT ? 1 : 2, 0);
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      context_->ProcessMouseWheel(Rml::Vector2f(0.0f, -event.wheel.y), 0);
      break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      context_->ProcessMouseLeave();
      break;
    default:
      break;
  }
}

void Ui::update() { context_->Update(); }

bool Ui::prepare(VkExtent2D size) {
  renderer_->beginCollecting(size);
  context_->Render();
  renderer_->endCollecting();
  prepared_ = true;
  return renderer_->changed();
}

void Ui::render(VkCommandBuffer commands, VkExtent2D size, std::uint64_t frameNumber) {
  VkExtent2D collected = renderer_->collectedSize();
  if (!prepared_ || collected.width != size.width || collected.height != size.height) prepare(size);
  prepared_ = false;
  renderer_->draw(commands, frameNumber);
}

}  // namespace archipelago::ui
