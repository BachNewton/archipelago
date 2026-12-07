#include "ui/stats_overlay.hpp"

#include "ui/graph_element.hpp"
#include "ui/rml_text.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace archipelago::ui {
namespace {

constexpr std::size_t kFrameSlots = 96;   // the frame-time graph: one bar per frame
constexpr std::size_t kSecondSlots = 48;  // the FPS graph: one bar per second
constexpr std::size_t kSampleSlots = 48;  // the GPU graph: one bar per system sample
constexpr double kTextInterval = 0.5;     // how often the numbers change, in seconds

constexpr const char* kDocument = R"(
<rml>
<head>
<style>
div { display: block; }
body { width: 100%; height: 100%; font-family: "JetBrains Mono"; font-weight: bold; font-size: 10dp; pointer-events: none; }
#panels { position: absolute; top: 0; right: 0; display: flex; flex-direction: row; }
.panel { width: 112dp; height: 56dp; padding: 3dp; margin-left: 2dp; }
.text { height: 12dp; white-space: nowrap; }
graph { display: block; width: 100%; height: 36dp; margin-top: 3dp; }
#fps { background-color: #002; color: #0ff; }
#fps graph { background-color: #013; }
#frame { background-color: #020; color: #0f0; }
#frame graph { background-color: #031; }
#gpu { background-color: #210; color: #f80; }
#gpu graph { background-color: #321; }
#cpu { background-color: #201; color: #f08; }
#cpu graph { background-color: #312; }
#caption { position: absolute; top: 62dp; right: 0; padding: 2dp 4dp; background-color: #000000c0; color: #ccc; font-weight: normal; white-space: nowrap; }
</style>
</head>
<body>
<div id="panels">
  <div class="panel" id="fps"><div class="text" id="fps-text"></div><graph id="fps-graph"></graph></div>
  <div class="panel" id="frame"><div class="text" id="frame-text"></div><graph id="frame-graph"></graph></div>
  <div class="panel" id="gpu"><div class="text" id="gpu-text"></div><graph id="gpu-graph"></graph></div>
  <div class="panel" id="cpu"><div class="text" id="cpu-text"></div><graph id="cpu-graph"></graph></div>
</div>
<div id="caption"></div>
</body>
</rml>
)";

template <class T>
void keepLast(std::deque<T>& values, std::size_t count) {
  while (values.size() > count) values.pop_front();
}

std::vector<float> toVector(const std::deque<float>& values) { return {values.begin(), values.end()}; }

}  // namespace

StatsOverlay::StatsOverlay(Rml::Context& context) {
  document_ = context.LoadDocumentFromMemory(kDocument, "[stats]");
  if (!document_) throw std::runtime_error("The stats overlay didn't load.");
  fpsText_ = document_->GetElementById("fps-text");
  frameText_ = document_->GetElementById("frame-text");
  gpuText_ = document_->GetElementById("gpu-text");
  cpuText_ = document_->GetElementById("cpu-text");
  caption_ = document_->GetElementById("caption");
  fpsGraph_ = dynamic_cast<GraphElement*>(document_->GetElementById("fps-graph"));
  frameGraph_ = dynamic_cast<GraphElement*>(document_->GetElementById("frame-graph"));
  gpuGraph_ = dynamic_cast<GraphElement*>(document_->GetElementById("gpu-graph"));
  cpuGraph_ = dynamic_cast<GraphElement*>(document_->GetElementById("cpu-graph"));
  document_->Show();
}

StatsOverlay::~StatsOverlay() { document_->Close(); }

void StatsOverlay::setVisible(bool visible) {
  if (visible == document_->IsVisible()) return;
  if (visible) {
    document_->Show();
  } else {
    document_->Hide();
  }
}

void StatsOverlay::setText(Rml::Element* element, const std::string& text) {
  if (element->GetInnerRML() != text) element->SetInnerRML(text);
}

void StatsOverlay::recordFrame(float frameSeconds) {
  float milliseconds = frameSeconds * 1000.0f;
  frameMilliseconds_.push_back(milliseconds);
  keepLast(frameMilliseconds_, kFrameSlots);
  frameTotalSinceText_ += milliseconds;
  frameSlowestSinceText_ = std::max(frameSlowestSinceText_, milliseconds);
  ++framesSinceText_;
  elapsed_ += frameSeconds;
  ++framesThisSecond_;
  if (elapsed_ - secondStarted_ >= 1.0) {
    fpsPerSecond_.push_back(static_cast<float>(framesThisSecond_ / (elapsed_ - secondStarted_)));
    keepLast(fpsPerSecond_, kSecondSlots);
    secondStarted_ = elapsed_;
    framesThisSecond_ = 0;
  }
}

void StatsOverlay::update(float displayInterval, const std::optional<stats::SystemSample>& system,
                          std::optional<float> gpuMilliseconds, const std::string& gpuName, bool refreshNumbers) {
  if (!document_->IsVisible()) return;
  if (gpuMilliseconds) {
    gpuWorkTotal_ += *gpuMilliseconds;
    gpuWorkSlowest_ = std::max(gpuWorkSlowest_, *gpuMilliseconds);
    ++gpuWorkFrames_;
  }

  // The graphs move every frame, on scales that hold still. The frame-time scale is twice the
  // display's budget, so the budget line stays put; late frames show white, topping out the graph.
  float budget = displayInterval > 0.0f ? displayInterval * 1000.0f : 1000.0f / 60.0f;
  if (!frameMilliseconds_.empty()) {
    std::vector<float> within, over;
    for (float ms : frameMilliseconds_) {
      bool late = ms > budget * 1.1f;
      within.push_back(late ? 0.0f : ms);
      over.push_back(late ? ms : 0.0f);
    }
    frameGraph_->set({{within, Rml::Colourb(0, 255, 0)}, {over, Rml::Colourb(255, 255, 255)}}, budget * 2.0f, kFrameSlots, 0.0f,
                     budget, Rml::Colourb(0, 255, 0, 110));
  }

  bool newSample = system && (!haveSample_ || system->cpuTotal != lastSample_.cpuTotal || system->cpuCores != lastSample_.cpuCores);
  if (newSample) {
    lastSample_ = *system;
    haveSample_ = true;
    if (system->gpuTotal) {
      gpuTotal_.push_back(*system->gpuTotal);
      gpuApp_.push_back(system->gpuApp.value_or(0.0f));
      keepLast(gpuTotal_, kSampleSlots);
      keepLast(gpuApp_, kSampleSlots);
      gpuGraph_->set({{toVector(gpuTotal_), Rml::Colourb(150, 75, 0)}, {toVector(gpuApp_), Rml::Colourb(255, 136, 0)}}, 100.0f,
                     kSampleSlots);
    }
    cpuGraph_->set({{lastSample_.cpuCores, Rml::Colourb(255, 0, 136)}}, 100.0f, lastSample_.cpuCores.size(), 1.0f);
  }

  // The numbers change only twice a second, summing up that half second, so they can be read.
  if (!refreshNumbers && elapsed_ - textUpdated_ < kTextInterval && !fpsText_->GetInnerRML().empty()) return;
  textUpdated_ = elapsed_;

  if (!fpsPerSecond_.empty()) {
    auto [low, high] = std::ranges::minmax(fpsPerSecond_);
    setText(fpsText_, std::format("{:.0f} FPS ({:.0f}-{:.0f})", fpsPerSecond_.back(), low, high));
    // The scale steps up in 50s and doesn't follow every change.
    float refresh = displayInterval > 0.0f ? 1.0f / displayInterval : 60.0f;
    float scale = std::max(refresh * 1.25f, std::ceil(high * 1.1f / 50.0f) * 50.0f);
    fpsGraph_->set({{toVector(fpsPerSecond_), Rml::Colourb(0, 255, 255)}}, scale, kSecondSlots);
  } else {
    setText(fpsText_, "-- FPS");
  }

  if (framesSinceText_ > 0) {
    setText(frameText_, std::format("{:.1f} MS ({:.1f} MAX)", frameTotalSinceText_ / framesSinceText_, frameSlowestSinceText_));
  }
  frameTotalSinceText_ = 0.0f;
  frameSlowestSinceText_ = 0.0f;
  framesSinceText_ = 0;

  if (haveSample_ && lastSample_.gpuTotal) {
    setText(gpuText_, lastSample_.gpuApp ? std::format("GPU {:.0f}% APP {:.0f}%", *lastSample_.gpuTotal, *lastSample_.gpuApp)
                                         : std::format("GPU {:.0f}%", *lastSample_.gpuTotal));
  } else {
    setText(gpuText_, "GPU --");
  }
  setText(cpuText_, haveSample_ ? std::format("CPU {:.0f}% APP {:.0f}%", lastSample_.cpuTotal, lastSample_.cpuApp) : "CPU --");

  std::string caption = escapeRml(gpuName);
  if (gpuWorkFrames_ > 0) {
    caption += std::format(" · GPU work {:.2f} ms a frame ({:.2f} max)", gpuWorkTotal_ / gpuWorkFrames_, gpuWorkSlowest_);
  }
  gpuWorkTotal_ = 0.0f;
  gpuWorkSlowest_ = 0.0f;
  gpuWorkFrames_ = 0;
  setText(caption_, caption);
}

}  // namespace archipelago::ui
