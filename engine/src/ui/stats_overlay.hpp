#pragma once

#include "stats/system_monitor.hpp"

#include <deque>
#include <optional>
#include <string>

namespace Rml {
class Context;
class Element;
class ElementDocument;
}  // namespace Rml

namespace archipelago::ui {

class GraphElement;

// Live graphs in the top-right corner, styled after three.js's stats panel: frames per second,
// each frame's time against the display's budget, the GPU's use and the CPU's use per core.
// The machine is shared, so GPU and CPU show both the total and the app's own share.
class StatsOverlay {
 public:
  explicit StatsOverlay(Rml::Context& context);
  ~StatsOverlay();

  void setVisible(bool visible);

  // Call once per displayed frame.
  void recordFrame(float frameSeconds);
  // The numbers change twice a second; `refreshNumbers` changes them now.
  void update(float displayInterval, const std::optional<stats::SystemSample>& system, std::optional<float> gpuMilliseconds,
              const std::string& gpuName, bool refreshNumbers = false);

 private:
  void setText(Rml::Element* element, const std::string& text);

  Rml::ElementDocument* document_ = nullptr;
  Rml::Element* fpsText_ = nullptr;
  Rml::Element* frameText_ = nullptr;
  Rml::Element* gpuText_ = nullptr;
  Rml::Element* cpuText_ = nullptr;
  Rml::Element* caption_ = nullptr;
  GraphElement* fpsGraph_ = nullptr;
  GraphElement* frameGraph_ = nullptr;
  GraphElement* gpuGraph_ = nullptr;
  GraphElement* cpuGraph_ = nullptr;

  std::deque<float> frameMilliseconds_;
  std::deque<float> fpsPerSecond_;
  std::deque<float> gpuTotal_, gpuApp_;
  double secondStarted_ = 0.0;
  double elapsed_ = 0.0;
  int framesThisSecond_ = 0;
  double textUpdated_ = 0.0;
  float frameTotalSinceText_ = 0.0f;
  float frameSlowestSinceText_ = 0.0f;
  int framesSinceText_ = 0;
  float gpuWorkTotal_ = 0.0f;
  float gpuWorkSlowest_ = 0.0f;
  int gpuWorkFrames_ = 0;
  bool haveSample_ = false;
  stats::SystemSample lastSample_;
};

}  // namespace archipelago::ui
