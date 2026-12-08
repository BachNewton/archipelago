#include "ui/caption.hpp"

#include "ui/rml_text.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include <stdexcept>

namespace archipelago::ui {
namespace {

constexpr const char* kDocument = R"(
<rml>
<head>
<style>
div { display: block; }
body { width: 100%; height: 100%; font-family: "JetBrains Mono"; font-size: 12dp; pointer-events: none; }
#caption { position: absolute; right: 16dp; bottom: 16dp; padding: 4dp 8dp; background-color: #10151ce0; color: #ffe29a; }
</style>
</head>
<body><div id="caption"></div></body>
</rml>
)";

}  // namespace

Caption::Caption(Rml::Context& context) {
  document_ = context.LoadDocumentFromMemory(kDocument, "[caption]");
  if (!document_) throw std::runtime_error("The caption didn't load.");
  text_ = document_->GetElementById("caption");
}

Caption::~Caption() { document_->Close(); }

void Caption::set(const std::string& text) {
  if (text == shown_) return;
  shown_ = text;
  text_->SetInnerRML(escapeRml(text));
  if (text.empty()) {
    document_->Hide();
  } else {
    document_->Show();
  }
}

}  // namespace archipelago::ui
