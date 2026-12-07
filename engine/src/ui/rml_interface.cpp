#include "ui/rml_interface.hpp"

#include "ui/rml_text.hpp"
#include "ui/ui.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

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
    document_->Show();
  }

  ~RmlDocument() override {
    document_->RemoveEventListener(Rml::EventId::Click, this);
    document_->RemoveEventListener(Rml::EventId::Mouseover, this);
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

  std::vector<std::string> takeClicks() override { return std::exchange(clicks_, {}); }
  std::vector<std::string> takeHovers() override { return std::exchange(hovers_, {}); }

  void ProcessEvent(Rml::Event& event) override {
    std::string id = nearestId(event.GetTargetElement());
    if (id.empty()) return;
    (event.GetId() == Rml::EventId::Click ? clicks_ : hovers_).push_back(std::move(id));
  }

 private:
  Rml::ElementDocument* document_ = nullptr;
  std::vector<std::string> clicks_;
  std::vector<std::string> hovers_;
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
