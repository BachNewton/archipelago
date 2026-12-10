#include "ui/rml_interface.hpp"

#include <archipelago/core/log.hpp>

#include "ui/rml_text.hpp"
#include "ui/ui.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>

#include <charconv>
#include <format>

#include <stdexcept>
#include <string>

namespace archipelago::ui {
namespace {

constexpr std::string_view kBaseStyle =
    "<style>div { display: block; } body { font-family: \"JetBrains Mono\"; }</style>";

std::string nearestId(Rml::Element* element) {
  for (; element; element = element->GetParentNode()) {
    if (!element->GetId().empty()) return element->GetId();
  }
  return {};
}

class RmlDocument final : public Document, public Rml::EventListener {
 public:
  RmlDocument(Rml::Context& context, std::string_view rml) {
    // The base style goes first in the head, so the document's own style overrides it.
    std::string markup(rml);
    std::size_t head = markup.find("<head>");
    if (head != std::string::npos) {
      markup.insert(head + 6, kBaseStyle);
    } else {
      std::size_t open = markup.find("<rml>");
      markup.insert(open == std::string::npos ? 0 : open + 5, "<head>" + std::string(kBaseStyle) + "</head>");
    }
    document_ = context.LoadDocumentFromMemory(markup, "[island document]");
    if (!document_) throw std::runtime_error("A document didn't load; the log says why.");
    document_->AddEventListener(Rml::EventId::Click, this);
    document_->AddEventListener(Rml::EventId::Mouseover, this);
    document_->AddEventListener(Rml::EventId::Change, this);
    document_->Show();
  }

  ~RmlDocument() override {
    document_->RemoveEventListener(Rml::EventId::Click, this);
    document_->RemoveEventListener(Rml::EventId::Mouseover, this);
    document_->RemoveEventListener(Rml::EventId::Change, this);
    document_->Close();
  }

  void show() override { document_->Show(); }
  void hide() override { document_->Hide(); }

  void setText(std::string_view id, std::string_view text) override { setMarkup(id, escapeRml(text)); }

  void setMarkup(std::string_view id, std::string_view rml) override {
    Rml::Element* element = document_->GetElementById(std::string(id));
    if (element && element->GetInnerRML() != rml) element->SetInnerRML(std::string(rml));
  }

  void setClass(std::string_view id, std::string_view className, bool on) override {
    if (Rml::Element* element = document_->GetElementById(std::string(id))) element->SetClass(std::string(className), on);
  }

  void scroll(std::string_view id, float dp) override {
    Rml::Element* element = document_->GetElementById(std::string(id));
    if (!element) return;
    float pixels = dp * document_->GetContext()->GetDensityIndependentPixelRatio();
    element->SetScrollTop(element->GetScrollTop() + pixels);
  }

  void scrollIntoView(std::string_view id) override {
    if (Rml::Element* element = document_->GetElementById(std::string(id))) {
      element->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest,
                                                         Rml::ScrollBehavior::Instant, Rml::ScrollParentage::Closest));
    }
  }

  void setStyle(std::string_view id, std::string_view property, std::string_view value) override {
    Rml::Element* element = document_->GetElementById(std::string(id));
    if (element && !element->SetProperty(std::string(property), std::string(value))) {
      log::warn("Couldn't set {} to \"{}\" on #{}", property, value, id);
    }
  }

  std::vector<std::string> takeClicks() override { return std::exchange(clicks_, {}); }
  std::vector<std::string> takeHovers() override { return std::exchange(hovers_, {}); }
  std::vector<std::string> takeChanges() override { return std::exchange(changes_, {}); }

  float value(std::string_view id) override {
    auto* input = dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById(std::string(id)));
    if (!input) return 0.0f;
    Rml::String text = input->GetValue();
    float value = 0.0f;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
  }

  void setValue(std::string_view id, float value) override {
    auto* input = dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById(std::string(id)));
    if (!input) return;
    std::string text = std::format("{}", value);
    if (input->GetValue() == text) return;
    settingValue_ = true;
    input->SetValue(text);
    settingValue_ = false;
  }

  void ProcessEvent(Rml::Event& event) override {
    std::string id = nearestId(event.GetTargetElement());
    if (id.empty()) return;
    switch (event.GetId()) {
      case Rml::EventId::Click: clicks_.push_back(std::move(id)); break;
      case Rml::EventId::Mouseover: hovers_.push_back(std::move(id)); break;
      case Rml::EventId::Change:
        if (!settingValue_) changes_.push_back(std::move(id));
        break;
      default: break;
    }
  }

 private:
  Rml::ElementDocument* document_ = nullptr;
  std::vector<std::string> clicks_;
  std::vector<std::string> hovers_;
  std::vector<std::string> changes_;
  bool settingValue_ = false;
};

}  // namespace

RmlInterface::RmlInterface(Ui& ui) : ui_(ui), context_(ui.context()) {}

RmlInterface::~RmlInterface() { clear(); }

void RmlInterface::addImage(std::string name, std::span<const unsigned char> png) { ui_.addImage(std::move(name), png); }

Document& RmlInterface::load(std::string_view rml) {
  documents_.push_back(std::make_unique<RmlDocument>(context_, rml));
  return *documents_.back();
}

void RmlInterface::clear() { documents_.clear(); }

}  // namespace archipelago::ui
