#include "ui/debug_menu.hpp"

#include "ui/rml_text.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace archipelago::ui {
namespace {

constexpr float kRepeatDelay = 0.35f;
constexpr float kRepeatInterval = 0.07f;

constexpr const char* kStyle = R"(
div { display: block; }
body { width: 100%; height: 100%; font-family: "JetBrains Mono"; font-size: 13dp; color: #d8dde3; }
#menu { position: absolute; left: 16dp; top: 16dp; width: 440dp; padding: 10dp 12dp; background-color: #10151ce8; border: 1dp #3a4a5c; }
.title { font-weight: bold; font-size: 15dp; color: #ffffff; margin-bottom: 4dp; }
.section { font-weight: bold; color: #8fb8e0; margin-top: 10dp; margin-bottom: 2dp; }
.option { display: flex; flex-direction: row; justify-content: space-between; padding: 3dp 6dp; }
.option.selected { background-color: #2b5d8f; color: #ffffff; }
.value { color: #9fe8d8; }
.option.selected .value { color: #ffffff; }
.step { padding: 0 5dp; color: #ffffff; }
.button-mark { color: #8fb8e0; }
#hint { margin-top: 10dp; color: #8893a0; font-size: 11dp; }
)";

std::string idOf(Rml::Element* element) {
  for (; element; element = element->GetParentNode()) {
    if (!element->GetId().empty()) return element->GetId();
  }
  return {};
}

// "option-12" -> 12; anything else -> false.
bool parseId(std::string_view id, std::string_view prefix, std::size_t& index) {
  if (!id.starts_with(prefix)) return false;
  auto [end, error] = std::from_chars(id.data() + prefix.size(), id.data() + id.size(), index);
  return error == std::errc() && end == id.data() + id.size();
}

}  // namespace

bool DebugMenu::Repeat::fire(bool down, float seconds) {
  if (!down) {
    held = -1.0f;
    return false;
  }
  if (held < 0.0f) {
    held = 0.0f;
    return true;
  }
  float before = held;
  held += seconds;
  if (held < kRepeatDelay) return false;
  // Fire once each time the held time crosses another interval past the delay.
  return std::floor((held - kRepeatDelay) / kRepeatInterval) != std::floor((before - kRepeatDelay) / kRepeatInterval) ||
         before < kRepeatDelay;
}

DebugMenu::DebugMenu(Rml::Context& context, DebugOptions& options) : options_(options) {
  std::string rml = std::format("<rml><head><style>{}</style></head><body><div id=\"menu\"><div class=\"title\">Debug menu</div>", kStyle);
  const auto& list = options_.options();
  for (std::size_t i = 0; i < list.size(); ++i) {
    const DebugOptions::Option& option = list[i];
    std::string label = escapeRml(option.label);
    switch (option.kind) {
      case DebugOptions::Kind::Section:
        // A section with no options under it doesn't show.
        if (i + 1 < list.size() && list[i + 1].kind != DebugOptions::Kind::Section) {
          rml += std::format("<div class=\"section\">{}</div>", label);
        }
        break;
      case DebugOptions::Kind::Toggle:
        rml += std::format("<div class=\"option\" id=\"option-{0}\"><span>{1}</span><span class=\"value\" id=\"value-{0}\"></span></div>", i,
                           label);
        break;
      case DebugOptions::Kind::Slider:
      case DebugOptions::Kind::Choice:
        rml += std::format(
            "<div class=\"option\" id=\"option-{0}\"><span>{1}</span><span><span class=\"step\" id=\"dec-{0}\">&lt;</span>"
            "<span class=\"value\" id=\"value-{0}\"></span><span class=\"step\" id=\"inc-{0}\">&gt;</span></span></div>",
            i, label);
        break;
      case DebugOptions::Kind::Button:
        rml += std::format("<div class=\"option\" id=\"option-{0}\"><span>{1}</span><span class=\"button-mark\">&gt;&gt;</span></div>", i,
                           label);
        break;
    }
  }
  rml += "<div id=\"hint\"></div></div></body></rml>";

  document_ = context.LoadDocumentFromMemory(rml, "[debug menu]");
  if (!document_) throw std::runtime_error("The debug menu didn't load.");
  hint_ = document_->GetElementById("hint");
  valueElements_.resize(list.size(), nullptr);
  shownValues_.resize(list.size());
  for (std::size_t i = 0; i < list.size(); ++i) {
    if (list[i].kind == DebugOptions::Kind::Section) continue;
    rows_.push_back(i);
    rowElements_.push_back(document_->GetElementById(std::format("option-{}", i)));
    valueElements_[i] = document_->GetElementById(std::format("value-{}", i));
  }
  document_->AddEventListener(Rml::EventId::Click, this);
  document_->AddEventListener(Rml::EventId::Mouseover, this);
  if (!rowElements_.empty()) rowElements_[0]->SetClass("selected", true);
  refreshValues();
}

DebugMenu::~DebugMenu() {
  document_->RemoveEventListener(Rml::EventId::Click, this);
  document_->RemoveEventListener(Rml::EventId::Mouseover, this);
  document_->Close();
}

void DebugMenu::setOpen(bool open) {
  open_ = open;
  if (open) {
    refreshValues();
    document_->Show();
  } else {
    document_->Hide();
  }
  up_ = down_ = left_ = right_ = Repeat{};
}

void DebugMenu::update(const MenuInput& input, float seconds) {
  if (!open_) return;
  if (up_.fire(input.up, seconds)) move(-1);
  if (down_.fire(input.down, seconds)) move(1);
  if (!rows_.empty()) {
    if (left_.fire(input.left, seconds)) adjust(rows_[selected_], -1);
    if (right_.fire(input.right, seconds)) adjust(rows_[selected_], 1);
    if (input.select) activate(rows_[selected_]);
  }
  if (!hintShown_ || input.device != hintDevice_) {
    hintDevice_ = input.device;
    hintShown_ = true;
    hint_->SetInnerRML(input.device == input::Device::Controller
                           ? "D-pad: choose and change · A: select · B or both sticks: close"
                           : "↑↓ choose · ←→ change · Enter: select · ~ or Esc: close");
  }
  refreshValues();
}

void DebugMenu::ProcessEvent(Rml::Event& event) {
  std::string id = idOf(event.GetTargetElement());
  std::size_t index = 0;
  if (event.GetId() == Rml::EventId::Mouseover) {
    if (parseId(id, "option-", index) || parseId(id, "dec-", index) || parseId(id, "inc-", index) || parseId(id, "value-", index)) {
      auto row = std::ranges::find(rows_, index);
      if (row != rows_.end()) select(static_cast<std::size_t>(row - rows_.begin()));
    }
    return;
  }
  if (parseId(id, "dec-", index)) {
    adjust(index, -1);
  } else if (parseId(id, "inc-", index)) {
    adjust(index, 1);
  } else if (parseId(id, "option-", index) || parseId(id, "value-", index)) {
    activate(index);
  }
  refreshValues();
}

void DebugMenu::select(std::size_t row) {
  if (row == selected_ || row >= rowElements_.size()) return;
  rowElements_[selected_]->SetClass("selected", false);
  selected_ = row;
  rowElements_[selected_]->SetClass("selected", true);
}

void DebugMenu::move(int direction) {
  if (rows_.empty()) return;
  auto count = static_cast<int>(rows_.size());
  select(static_cast<std::size_t>((static_cast<int>(selected_) + direction + count) % count));
}

void DebugMenu::adjust(std::size_t index, int direction) {
  const DebugOptions::Option& option = options_.options()[index];
  if (option.kind == DebugOptions::Kind::Slider) {
    float stepped = std::round((*option.number + direction * option.step) / option.step) * option.step;
    *option.number = std::clamp(stepped, option.min, option.max);
  } else if (option.kind == DebugOptions::Kind::Choice) {
    // Round from the last back to the first, and the other way.
    float count = option.max + 1.0f;
    *option.number = std::fmod(std::round(*option.number) + static_cast<float>(direction) + count, count);
  } else if (option.kind == DebugOptions::Kind::Toggle) {
    *option.flag = direction > 0;
  }
}

void DebugMenu::activate(std::size_t index) {
  const DebugOptions::Option& option = options_.options()[index];
  if (option.kind == DebugOptions::Kind::Toggle) {
    *option.flag = !*option.flag;
  } else if (option.kind == DebugOptions::Kind::Choice) {
    adjust(index, 1);
  } else if (option.kind == DebugOptions::Kind::Button && option.action) {
    option.action();
  }
}

std::string DebugMenu::valueText(const DebugOptions::Option& option) const {
  if (option.kind == DebugOptions::Kind::Toggle) return *option.flag ? "ON" : "OFF";
  if (option.kind == DebugOptions::Kind::Choice) {
    if (option.names.empty()) return {};
    auto chosen = static_cast<std::size_t>(std::clamp(std::round(*option.number), 0.0f, option.max));
    return option.names[chosen];
  }
  if (option.step >= 1.0f) return std::format("{:.0f}", *option.number);
  if (option.step >= 0.1f) return std::format("{:.1f}", *option.number);
  return std::format("{:.2f}", *option.number);
}

void DebugMenu::refreshValues() {
  const auto& list = options_.options();
  for (std::size_t i = 0; i < list.size(); ++i) {
    if (!valueElements_[i]) continue;
    std::string text = valueText(list[i]);
    if (text != shownValues_[i]) {
      valueElements_[i]->SetInnerRML(text);
      shownValues_[i] = text;
    }
  }
}

}  // namespace archipelago::ui
