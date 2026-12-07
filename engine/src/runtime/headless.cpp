#include <archipelago/core/log.hpp>
#include <archipelago/engine/runtime.hpp>

#include "render/gpu.hpp"
#include "render/png.hpp"
#include "render/renderer.hpp"
#include "runtime/engine_options.hpp"
#include "stats/system_monitor.hpp"
#include "ui/debug_menu.hpp"
#include "ui/stats_overlay.hpp"
#include "ui/ui.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace archipelago {

int runHeadless(Game& game, const HeadlessOptions& options) {
  render::Gpu gpu({.validation = options.graphics.validation, .preferredGpu = options.graphics.gpu});
  gpu.createDevice(VK_NULL_HANDLE);

  physics::World world;
  input::Input input;  // nothing is pressed in a headless run
  EngineSettings settings;
  DebugOptions debug;
  addEngineOptions(debug, settings, options.projectName);
  GameContext context(world, input, debug);
  game.start(context);
  const float step = 1.0f / game.physicsStepsPerSecond();
  for (int frame = 0; frame < options.frames && !context.quitRequested(); ++frame) {
    game.update(context, step);
    world.step(step);
  }

  constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_SRGB;
  VkExtent2D size{static_cast<std::uint32_t>(options.width), static_cast<std::uint32_t>(options.height)};
  render::Renderer renderer(gpu, kFormat, size);

  // The interface, when asked for: the stats overlay and the debug menu, drawn over the picture.
  bool showUi = options.showStats || options.showDebugMenu;
  std::unique_ptr<ui::Ui> ui;
  std::unique_ptr<ui::StatsOverlay> statsOverlay;
  std::unique_ptr<ui::DebugMenu> debugMenu;
  std::unique_ptr<stats::SystemMonitor> monitor;
  std::uint64_t frameNumber = 0;
  if (showUi) {
    ui = std::make_unique<ui::Ui>(gpu, kFormat);
    ui->resize(size, 1.0f);
    statsOverlay = std::make_unique<ui::StatsOverlay>(ui->context());
    statsOverlay->setVisible(options.showStats);
    debugMenu = std::make_unique<ui::DebugMenu>(ui->context(), debug);
    debugMenu->setOpen(options.showDebugMenu);
    if (options.showStats) monitor = std::make_unique<stats::SystemMonitor>(stats::GpuIdentity{gpu.vendorId(), gpu.luid()});
  }
  auto overlay = [&](VkCommandBuffer commands) { ui->render(commands, size, frameNumber); };
  render::Renderer::Overlay drawUi = showUi ? render::Renderer::Overlay(overlay) : render::Renderer::Overlay();

  // Timed frames, each simulated and drawn in turn: whole frames, and their two halves.
  if (options.timedFrames > 0) {
    std::vector<double> frames, simulating, drawing;
    using Clock = std::chrono::steady_clock;
    auto since = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    for (int frame = 0; frame < options.timedFrames; ++frame) {
      auto start = Clock::now();
      game.update(context, step);
      world.step(step);
      simulating.push_back(since(start));
      auto drawStart = Clock::now();
      render::Scene timed;
      game.draw(context, timed);
      if (statsOverlay) {
        statsOverlay->update(step, std::nullopt, std::nullopt, gpu.name());
        ui->update();
      }
      ++frameNumber;
      renderer.drawAndWait(timed, drawUi);
      drawing.push_back(since(drawStart));
      frames.push_back(since(start));
      if (statsOverlay) statsOverlay->recordFrame(static_cast<float>(frames.back() / 1000.0));
    }
    auto report = [&](const char* what, std::vector<double> ms) {
      std::ranges::sort(ms);
      auto at = [&](double fraction) { return ms[static_cast<std::size_t>(fraction * static_cast<double>(ms.size() - 1))]; };
      log::info("  {:<11} slowest {:6.2f} ms, 99th percentile {:6.2f} ms, median {:6.2f} ms", what, ms.back(), at(0.99), at(0.5));
    };
    log::info("Timed {} frames at {}x{}{}:", frames.size(), options.width, options.height, showUi ? " with the interface" : "");
    report("frame", frames);
    report("simulating", simulating);
    report("drawing", drawing);
  }

  render::Scene scene;
  game.draw(context, scene);
  if (showUi) {
    if (monitor) std::this_thread::sleep_for(std::chrono::milliseconds(600));  // let the monitor take a sample
    if (statsOverlay) {
      statsOverlay->update(1.0f / 60.0f, monitor ? monitor->latest() : std::nullopt, std::nullopt, gpu.name(), true);
    }
    if (debugMenu) debugMenu->update({}, 0.0f);
    ui->update();
  }
  ++frameNumber;
  render::Pixels pixels = renderer.capture(scene, drawUi);
  render::writePng(options.output, pixels);
  log::info("Rendered frame {} ({}x{}) to {}", options.frames, options.width, options.height, options.output.string());

  debugMenu.reset();
  statsOverlay.reset();
  ui.reset();

  if (gpu.validating()) {
    if (gpu.validationErrors() > 0) {
      log::error("Vulkan validation reported {} error(s).", gpu.validationErrors());
      return 1;
    }
    log::info("Vulkan validation: no errors.");
  }
  return 0;
}

}  // namespace archipelago
