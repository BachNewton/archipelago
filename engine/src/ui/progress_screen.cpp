#include "ui/progress_screen.hpp"

#include "ui/rml_text.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <format>
#include <stdexcept>

namespace archipelago::ui {
namespace {

constexpr const char* kDocument = R"(
<rml>
<head>
<style>
div { display: block; }
body { width: 100%; height: 100%; font-family: "JetBrains Mono"; font-size: 14dp; pointer-events: none; }
#panel { position: absolute; left: 50%; top: 50%; width: 480dp; margin-left: -240dp; margin-top: -60dp;
         padding: 20dp 24dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-size: 18dp; font-weight: bold; margin-bottom: 14dp; }
#bar { height: 10dp; background-color: #26303c; }
#fill { height: 10dp; width: 0%; background-color: #3fbf7f; }
#detail { margin-top: 10dp; color: #a9b6c4; }
#detail.problem { color: #ffb0b0; }
</style>
</head>
<body>
<div id="panel">
  <div id="title"></div>
  <div id="bar"><div id="fill"></div></div>
  <div id="detail"></div>
</div>
</body>
</rml>
)";

}  // namespace

ProgressScreen::ProgressScreen(Rml::Context& context, const std::string& title) {
  document_ = context.LoadDocumentFromMemory(kDocument, "[progress]");
  if (!document_) throw std::runtime_error("The progress screen didn't load.");
  document_->GetElementById("title")->SetInnerRML(escapeRml(title));
  fill_ = document_->GetElementById("fill");
  detail_ = document_->GetElementById("detail");
  document_->Show();
}

ProgressScreen::~ProgressScreen() { document_->Close(); }

void ProgressScreen::set(float share, const std::string& detail, const std::string& problem) {
  std::string width = std::format("{:.1f}%", std::clamp(share, 0.0f, 1.0f) * 100.0f);
  std::string key = width + '\n' + detail + '\n' + problem;
  if (key == shown_) return;
  shown_ = key;
  fill_->SetProperty("width", width);
  detail_->SetInnerRML(escapeRml(problem.empty() ? detail : problem));
  detail_->SetClass("problem", !problem.empty());
}

}  // namespace archipelago::ui
