#include "ui/notices.hpp"

#include "ui/rml_text.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include <stdexcept>

namespace archipelago::ui {
namespace {

constexpr float kShowSeconds = 5.0f;
constexpr std::size_t kMostShown = 3;

constexpr const char* kDocument = R"(
<rml>
<head>
<style>
div { display: block; }
body { width: 100%; height: 100%; font-family: "JetBrains Mono"; font-size: 12dp; pointer-events: none; }
#notices { position: absolute; left: 16dp; bottom: 16dp; max-width: 900dp; }
.notice { margin-top: 4dp; padding: 4dp 8dp; background-color: #10151ce0; color: #cfe8d8; border-left: 3dp #3fbf7f; }
.notice.error { color: #ffd0d0; border-left: 3dp #e05050; }
</style>
</head>
<body><div id="notices"></div></body>
</rml>
)";

}  // namespace

Notices::Notices(Rml::Context& context) {
  document_ = context.LoadDocumentFromMemory(kDocument, "[notices]");
  if (!document_) throw std::runtime_error("The notices didn't load.");
  document_->Show();
}

Notices::~Notices() { document_->Close(); }

void Notices::info(std::string text) {
  std::erase_if(notices_, [](const Notice& notice) { return notice.error; });
  notices_.push_back({std::move(text), false});
  dirty_ = true;
}

void Notices::error(std::string text) {
  std::erase_if(notices_, [](const Notice& notice) { return notice.error; });
  notices_.push_back({std::move(text), true});
  dirty_ = true;
}

void Notices::update(float seconds) {
  std::size_t before = notices_.size();
  for (Notice& notice : notices_) notice.age += seconds;
  std::erase_if(notices_, [](const Notice& notice) { return !notice.error && notice.age > kShowSeconds; });
  while (notices_.size() > kMostShown) notices_.erase(notices_.begin());
  if (dirty_ || notices_.size() != before) show();
}

void Notices::show() {
  std::string rml;
  for (const Notice& notice : notices_) {
    rml += std::string("<div class=\"notice") + (notice.error ? " error" : "") + "\">" + escapeRml(notice.text) + "</div>";
  }
  document_->GetElementById("notices")->SetInnerRML(rml);
  dirty_ = false;
}

}  // namespace archipelago::ui
