#include <archipelago/core/log.hpp>
#include <archipelago/engine/runtime.hpp>

#include "input/input_script.hpp"
#include "render/gpu.hpp"
#include "render/png.hpp"
#include "render/renderer.hpp"
#include "runtime/cargo_loader.hpp"
#include "runtime/engine_options.hpp"
#include "runtime/tuning_loader.hpp"
#include "runtime/video_writer.hpp"
#include "stats/system_monitor.hpp"
#include "ui/debug_menu.hpp"
#include "ui/rml_interface.hpp"
#include "ui/stats_overlay.hpp"
#include "ui/ui.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>
#include <memory>
#include <thread>
#include <vector>

namespace archipelago {
namespace {

// A count with its thousands apart: 1,234,567.
std::string grouped(std::uint64_t value) {
  std::string digits = std::to_string(value);
  for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
  return digits;
}

std::string megabytes(std::uint64_t bytes) { return std::format("{:.1f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0)); }

void reportWork(const render::Renderer::Work& work, const physics::World::Counts& physics, const HeadlessOptions& options,
                const std::string& gpu) {
  double pixels = static_cast<double>(options.width) * options.height;
  log::info("Work for frame {} at {}x{}, on {}:", options.frames, options.width, options.height, gpu);
  log::info("  {:<10} {:>6} {:>7} {:>11} {:>12} {:>12} {:>9}", "pass", "draws", "shapes", "triangles", "vertex runs", "pixel runs",
            "per pixel");
  for (std::size_t i = 0; i < work.passes.size(); ++i) {
    const render::Renderer::Work::Pass& pass = work.passes[i];
    if (!pass.happened) {
      log::info("  {:<10} {:>6}", pass.name, "none");
      continue;
    }
    // The interface draws itself, so only its shader runs are counted; shadows' pixels are the
    // shadow map's, not the picture's.
    bool interface = std::string_view(pass.name) == "interface";
    bool shadows = i == 0;
    bool runs = work.shaderRunsCounted;
    log::info("  {:<10} {:>6} {:>7} {:>11} {:>12} {:>12} {:>9}", pass.name, interface ? "-" : grouped(pass.draws),
              interface ? "-" : grouped(pass.shapes), interface ? "-" : grouped(pass.triangles), runs ? grouped(pass.vertexRuns) : "-",
              runs ? grouped(pass.pixelRuns) : "-",
              runs && !shadows ? std::format("{:.2f}", static_cast<double>(pass.pixelRuns) / pixels) : "");
  }
  if (!work.shaderRunsCounted) log::info("  (this GPU can't count shader runs)");
  log::info("  GPU memory: {} in use; textures {}, meshes {}", megabytes(work.gpuBytes), megabytes(work.textureBytes),
            megabytes(work.meshBytes));
  log::info("  Physics: {} bodies, {} awake", grouped(physics.bodies), grouped(physics.awake));
}

}  // namespace

int runHeadless(const IslandEntry& entry, const HeadlessOptions& options) {
  render::Gpu gpu({.validation = options.graphics.validation, .preferredGpu = options.graphics.gpu});
  gpu.createDevice(VK_NULL_HANDLE);

  constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_SRGB;
  VkExtent2D size{static_cast<std::uint32_t>(options.width), static_cast<std::uint32_t>(options.height)};
  render::Renderer renderer(gpu, kFormat, size);
  ui::Ui ui(gpu, kFormat);
  ui.resize(size, 1.0f);

  physics::World world;
  input::Input input;  // nothing is pressed in a headless run, unless a script plays it
  std::optional<input::InputScript> script;
  if (!options.inputScript.empty()) script = input::InputScript::read(options.inputScript);
  EngineSettings settings;
  DebugOptions debug;
  Tuning tuning;
  ui::RmlInterface islandInterface(ui);
  AppContext::Window window;
  window.size = [&] { return glm::vec2(static_cast<float>(options.width), static_cast<float>(options.height)); };
  // The island's files that aren't on disk yet download before it starts.
  Cargo cargo = findCargo(entry.files, options.cargo);
  if (std::ranges::any_of(cargo.files(), [](const Cargo::File& file) { return file.location.empty(); })) {
    CargoDownload download(cargo, options.cargo);
    log::info("Downloading {}'s files", entry.info.name);
    while (true) {
      CargoDownload::Progress progress = download.progress();
      if (progress.finished) break;
      if (!progress.problem.empty()) throw std::runtime_error("Downloading the island's files: " + progress.problem);
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  }
  IslandContext context(AppContext(input, islandInterface, std::move(window)), world, debug, tuning, cargo, false);
  addEngineOptions(debug, settings, std::string(entry.info.name));
  std::unique_ptr<Island> island = entry.create();
  island->start(context);
  if (auto problem = applyTuning(tuning, readTuning(entry.files))) log::warn("{}", *problem);
  if (!options.tuning.empty()) {
    std::string overrides;
    for (const std::string& line : options.tuning) overrides += line + "\n";
    if (auto problem = applyTuning(tuning, overrides)) throw std::runtime_error("--tune: " + *problem);
  }
  const float step = 1.0f / island->physicsStepsPerSecond();
  double time = 0.0;  // simulated seconds since the run began
  auto simulate = [&] {
    if (script) script->apply(input, time, step);
    island->update(context, step);
    world.step(step);
    time += step;
  };
  for (int frame = 0; frame < options.frames && !context.quitRequested(); ++frame) simulate();

  // The engine's own interface, when asked for: the stats overlay and the debug menu.
  std::unique_ptr<ui::StatsOverlay> statsOverlay;
  std::unique_ptr<ui::DebugMenu> debugMenu;
  std::unique_ptr<stats::SystemMonitor> monitor;
  if (options.showStats) {
    statsOverlay = std::make_unique<ui::StatsOverlay>(ui.context());
    monitor = std::make_unique<stats::SystemMonitor>(stats::GpuIdentity{gpu.vendorId(), gpu.luid()});
  }
  debugMenu = std::make_unique<ui::DebugMenu>(ui.context(), debug);
  debugMenu->setOpen(options.showDebugMenu);
  std::uint64_t frameNumber = 0;
  render::Renderer::Overlay drawUi = [&](VkCommandBuffer commands) { ui.render(commands, size, frameNumber); };

  // Timed frames, each simulated and drawn in turn: whole frames, and their two halves.
  if (options.timedFrames > 0) {
    std::vector<double> frames, simulating, drawing;
    using Clock = std::chrono::steady_clock;
    auto since = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    for (int frame = 0; frame < options.timedFrames; ++frame) {
      auto start = Clock::now();
      simulate();
      simulating.push_back(since(start));
      auto drawStart = Clock::now();
      render::Scene timed;
      island->draw(context, timed);
      if (statsOverlay) {
        statsOverlay->update(step, std::nullopt, std::nullopt, gpu.name());
        ui.update();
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
    log::info("Timed {} frames at {}x{}:", frames.size(), options.width, options.height);
    report("frame", frames);
    report("simulating", simulating);
    report("drawing", drawing);
  }

  if (options.recordSeconds > 0.0) {
    // A video: frames at even times, physics stepping between them as it would in play.
    const int perSecond = options.recordFramesPerSecond;
    const int count = static_cast<int>(std::lround(options.recordSeconds * perSecond));
    VideoWriter video(options.output, size.width, size.height, perSecond);
    renderer.setFrameSeconds(1.0f / static_cast<float>(perSecond));
    const double start = time;
    for (int frame = 0; frame < count && !context.quitRequested(); ++frame) {
      double at = start + static_cast<double>(frame) / perSecond;
      while (time + step * 0.5 < at) simulate();
      render::Scene scene;
      island->draw(context, scene);
      debugMenu->update({}, 0.0f);
      ui.update();
      ++frameNumber;
      video.add(renderer.capture(scene, drawUi));
    }
    video.finish();
    log::info("Recorded {:.1f} s ({} frames, {} a second, {}x{}) to {}", options.recordSeconds, count, perSecond, options.width,
              options.height, options.output.string());
  } else {
    render::Scene scene;
    island->draw(context, scene);
    if (monitor) std::this_thread::sleep_for(std::chrono::milliseconds(600));  // let the monitor take a sample
    if (statsOverlay) statsOverlay->update(1.0f / 60.0f, monitor ? monitor->latest() : std::nullopt, std::nullopt, gpu.name(), true);
    debugMenu->update({}, 0.0f);
    ui.update();
    // A first frame for the exposure to settle on, so the pictured one is drawn at it, as in play.
    ++frameNumber;
    renderer.drawAndWait(scene, drawUi);
    ++frameNumber;
    render::Pixels pixels = renderer.capture(scene, drawUi);
    render::writePng(options.output, pixels);
    log::info("Rendered frame {} ({}x{}) to {}", options.frames, options.width, options.height, options.output.string());
    if (options.countWork) {
      // Drawn again to be counted, now that its textures and meshes are on the GPU.
      render::Renderer::Work work;
      ++frameNumber;
      renderer.drawAndWait(scene, drawUi, &work);
      reportWork(work, world.counts(), options, gpu.name());
    }
  }

  debugMenu.reset();
  statsOverlay.reset();
  islandInterface.clear();
  island.reset();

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
