#include <archipelago/core/log.hpp>
#include <archipelago/core/process.hpp>
#include <archipelago/engine/runtime.hpp>

#include "input/input_driver.hpp"
#include "render/gpu.hpp"
#include "render/presenter.hpp"
#include "render/renderer.hpp"
#include "runtime/cargo_loader.hpp"
#include "runtime/engine_options.hpp"
#include "runtime/fixed_step.hpp"
#include "runtime/tuning_loader.hpp"
#include "runtime/window_icon.hpp"
#include "runtime/window_support.hpp"
#include "stats/system_monitor.hpp"
#include "ui/caption.hpp"
#include "ui/debug_menu.hpp"
#include "ui/rml_interface.hpp"
#include "ui/notices.hpp"
#include "ui/progress_screen.hpp"
#include "ui/stats_overlay.hpp"
#include "ui/ui.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#if defined(ARCHIPELAGO_DEV)
#include "runtime/dev_watcher.hpp"
#endif

namespace archipelago {
namespace {

// The engine's own actions: the debug menu's, which work in every island.
struct EngineActions {
  explicit EngineActions(input::Input& input) {
    using namespace input;
    toggleMenu = input.addButton("debug_menu", {Key::Grave, ControllerChord{ControllerButton::LeftStickPress, ControllerButton::RightStickPress}});
    up = input.addButton("menu_up", {Key::Up, Key::W, ControllerButton::DpadUp});
    down = input.addButton("menu_down", {Key::Down, Key::S, ControllerButton::DpadDown});
    left = input.addButton("menu_left", {Key::Left, Key::A, ControllerButton::DpadLeft});
    right = input.addButton("menu_right", {Key::Right, Key::D, ControllerButton::DpadRight});
    select = input.addButton("menu_select", {Key::Enter, Key::Space, ControllerButton::South});
    close = input.addButton("menu_close", {Key::Escape, ControllerButton::East});
  }
  input::ButtonAction toggleMenu, up, down, left, right, select, close;
};

// The shadow area as a glowing outline in the world: the box in which shapes get shadows.
void addOutline(render::Scene& scene, const render::Renderer::ShadowArea& area) {
  float h = area.halfSize;
  float thickness = h * 0.004f;
  glm::vec3 axes[3] = {area.right, area.up, area.toSun};
  // Each of the box's twelve edges runs along one axis, at one of four corners across the other two.
  for (int along = 0; along < 3; ++along) {
    glm::vec3 a = axes[(along + 1) % 3];
    glm::vec3 b = axes[(along + 2) % 3];
    for (glm::vec2 corner : {glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, 1)}) {
      glm::mat4 transform(1.0f);
      transform[0] = glm::vec4(a * thickness, 0.0f);
      transform[1] = glm::vec4(b * thickness, 0.0f);
      transform[2] = glm::vec4(axes[along] * (2.0f * h + thickness), 0.0f);
      transform[3] = glm::vec4(area.center + (a * corner.x + b * corner.y) * h, 1.0f);
      scene.boxes.push_back({transform, glm::vec3(1.0f, 0.8f, 0.25f), render::Surface::Glowing});
    }
  }
}

std::string shadowAreaText(const render::Renderer::ShadowArea& area) {
  return std::format("Shadow map: {0} x {0} texels over {1:.0f} x {1:.0f} m, {2:.1f} cm a texel, following the camera",
                     render::Renderer::kShadowMapSize, area.halfSize * 2.0f, area.texel * 100.0f);
}

}  // namespace

int runWindowed(const IslandEntry& entry, const WindowOptions& options) {
  SdlSession sdl;
  std::unique_ptr<SDL_Window, WindowDeleter> window(SDL_CreateWindow(
      options.title.c_str(), options.width, options.height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
  if (!window) throw std::runtime_error(std::string("Opening the window: ") + SDL_GetError());
  setWindowIcon(window.get(), options.icon);
  SDL_RaiseWindow(window.get());

  Uint32 extensionCount = 0;
  const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);
  if (!extensions) throw std::runtime_error(std::string("Vulkan can't draw in this window: ") + SDL_GetError());
  render::Gpu gpu({.instanceExtensions = {extensions, extensions + extensionCount},
                   .validation = options.graphics.validation,
                   .preferredGpu = options.graphics.gpu});

  VkSurfaceKHR surface = VK_NULL_HANDLE;
  if (!SDL_Vulkan_CreateSurface(window.get(), gpu.instance(), nullptr, &surface)) {
    throw std::runtime_error(std::string("Connecting Vulkan to the window: ") + SDL_GetError());
  }
  struct SurfaceGuard {
    VkInstance instance;
    VkSurfaceKHR surface;
    ~SurfaceGuard() { SDL_Vulkan_DestroySurface(instance, surface, nullptr); }
  } surfaceGuard{gpu.instance(), surface};
  gpu.createDevice(surface);

  int exitCode = 0;
  {
    std::unique_ptr<Island> island = entry.create();
    render::Presenter presenter(gpu, surface, pixelSize(window.get()));
    render::Renderer renderer(gpu, presenter.format(), presenter.extent().width > 0 ? presenter.extent() : VkExtent2D{1, 1},
                              island->hasWorld() ? render::Renderer::Mode::Scene : render::Renderer::Mode::InterfaceOnly);
    ui::Ui ui(gpu, presenter.format());
    // The machine's CPU and GPU use, sampled only while the overlay shows it.
    std::optional<stats::SystemMonitor> monitor;

    physics::World world;
    input::Input islandInput;
    input::Input engineInput;
    EngineActions actions(engineInput);
    input::InputDriver driver(window.get());

    EngineSettings settings;
    settings.showStats = options.showStats && island->hasWorld();
    settings.limitToDisplay = options.limitToDisplay;
    DebugOptions debug;
    Tuning tuning;
    ui::StatsOverlay statsOverlay(ui.context());
    ui::Notices notices(ui.context());
    ui::Caption shadowCaption(ui.context());
    ui::RmlInterface islandInterface(ui);
    CursorShapes cursors;
    std::uint64_t frameNumber = 0;

    // The island's files that aren't on disk yet download before it starts, with their progress
    // on a screen of its own. Escape or a controller's Back button quits instead, as in every island.
    Cargo cargo = findCargo(entry.files, options.cargo);
    if (std::ranges::any_of(cargo.files(), [](const Cargo::File& file) { return file.location.empty(); })) {
      input::ButtonAction quit = engineInput.addButton("quit_download", {input::Key::Escape, input::ControllerButton::Back});
      CargoDownload download(cargo, options.cargo);
      statsOverlay.setVisible(false);
      ui::ProgressScreen screen(ui.context(), std::format("Downloading {}", entry.info.name));
      bool quitting = false;
      while (!quitting) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
          if (event.type == SDL_EVENT_QUIT) quitting = true;
          handleFullscreenKeys(event, window.get());
          if (isMouseEvent(event)) ui.handleMouse(event, SDL_GetWindowPixelDensity(window.get()));
          driver.handle(event);
        }
        driver.resolve(engineInput, 1.0f / 60.0f);
        driver.endFrame();
        if (engineInput.pressed(quit)) quitting = true;
        CargoDownload::Progress progress = download.progress();
        if (progress.finished) break;
        float share = progress.total > 0 ? static_cast<float>(static_cast<double>(progress.done) / static_cast<double>(progress.total)) : 1.0f;
        std::string detail = std::format("{:.1f} of {:.1f} MB", static_cast<double>(progress.done) / 1e6, static_cast<double>(progress.total) / 1e6);
        std::string problem;
        if (!progress.problem.empty()) problem = std::format("Couldn't download: {}. Trying again in {} s.", progress.problem, progress.retryIn);
        screen.set(share, detail, problem);

        VkExtent2D pixels = pixelSize(window.get());
        if (windowShowsNothing(window.get(), pixels)) {
          SDL_Delay(16);
          continue;
        }
        ui.resize(pixels, SDL_GetWindowDisplayScale(window.get()));
        ui.update();
        render::Scene scene;
        scene.skyColor = glm::vec3(0.012f, 0.016f, 0.024f);
        scene.hazeRange = 0.0f;
        ++frameNumber;
        presenter.present(renderer, scene, pixels, [&](VkCommandBuffer commands) { ui.render(commands, renderer.size(), frameNumber); });
      }
      if (quitting) {
        vkDeviceWaitIdle(gpu.device());
        if (options.returnFocusTo) allowToTakeFocus(options.returnFocusTo);
        return 0;
      }
    }

    IslandContext context({islandInput, islandInterface,
                           AppContext::Window{[&](bool visible) { setWindowVisible(window.get(), visible); },
                                              [&] { return windowFocused(window.get()); },
                                              [&] {
                                                VkExtent2D pixels = pixelSize(window.get());
                                                return glm::vec2(static_cast<float>(pixels.width), static_cast<float>(pixels.height));
                                              },
                                              [&](Cursor cursor) { cursors.set(cursor); }}},
                          world, debug, tuning, cargo, true,
                          {[&](const std::shared_ptr<const render::Mesh>& mesh) { renderer.prepare(mesh); },
                           [&](const std::shared_ptr<const render::Mesh>& mesh) { return renderer.ready(mesh); }});

    addEngineOptions(debug, settings, std::string(entry.info.name), island->hasWorld());
    island->start(context);
    settings.antiAliasing = options.graphics.antiAliasing && island->antiAliasing();
    if (auto problem = applyTuning(tuning, readTuning(entry.files))) notices.error(*problem);
    ui::DebugMenu debugMenu(ui.context(), debug);
    debugMenu.setOpen(false);

#if defined(ARCHIPELAGO_DEV)
    DevWatcher watcher(std::string(entry.files.folder), ARCHIPELAGO_ENGINE_SHADER_DIR);
#endif

    FixedStepClock clock(1.0f / island->physicsStepsPerSecond());
    FrameTimeSmoother smoother;
    Uint64 previous = SDL_GetTicksNS();
    const Uint64 started = previous;
    if (options.fullscreen) SDL_SetWindowFullscreen(window.get(), true);
    // Where each frame's time went on the CPU, to say what held up a slow one.
    using Clock = std::chrono::steady_clock;
    struct Sections {
      float events = 0, update = 0, physics = 0, interface = 0, draw = 0, present = 0;
    } sections, previousSections;
    Clock::time_point mark;
    auto lap = [&mark](float& into) {
      auto now = Clock::now();
      into = std::chrono::duration<float, std::milli>(now - mark).count();
      mark = now;
    };
    bool running = true;
    while (running && !context.quitRequested()) {
      mark = Clock::now();
      previousSections = std::exchange(sections, {});
      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) running = false;
        handleFullscreenKeys(event, window.get());
#if defined(ARCHIPELAGO_DEV)
        if (isKeyDown(event, SDL_SCANCODE_F5)) context.quit(kRestartExitCode);
#endif
        if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
          // A button still down from another window, such as an island that just quit, isn't a new press.
          driver.block(islandInput);
          driver.block(engineInput);
        }
        if (isMouseEvent(event)) ui.handleMouse(event, SDL_GetWindowPixelDensity(window.get()));
        driver.handle(event);
      }

      Uint64 now = SDL_GetTicksNS();
      float frameSeconds = static_cast<float>(now - previous) / 1e9f;
      previous = now;
      float interval = displayInterval(window.get());
      float seconds = smoother.next(frameSeconds, interval);
      lap(sections.events);

      // A frame far over the display's budget: say where the previous frame's time went.
      float budget = interval > 0.0f ? interval : 1.0f / 60.0f;
      if (frameNumber > 0 && frameSeconds > std::max(2.5f * budget, 0.025f)) {
        const render::Presenter::Timings& p = presenter.timings();
        SDL_WindowFlags flags = SDL_GetWindowFlags(window.get());
        log::warn("Slow frame at {:.1f} s ({}{}{}, GPU work {:.2f} ms): {:.1f} ms. Events {:.1f}, update {:.1f}, physics {:.1f}, "
                  "interface {:.1f}, draw {:.1f}, present {:.1f} (waiting for the GPU {:.1f}, window image {:.1f}, recording {:.1f}, "
                  "submitting {:.1f}, presenting {:.1f}); outside the frame {:.1f}",
                  static_cast<double>(now - started) / 1e9, (flags & SDL_WINDOW_FULLSCREEN) ? "fullscreen" : "windowed",
                  (flags & SDL_WINDOW_INPUT_FOCUS) ? ", focused" : "", SDL_GetWindowRelativeMouseMode(window.get()) ? ", mouse held" : "",
                  presenter.gpuMilliseconds().value_or(0.0f), frameSeconds * 1000.0f, previousSections.events, previousSections.update, previousSections.physics,
                  previousSections.interface, previousSections.draw, previousSections.present, p.waitingForGpu, p.acquiring,
                  p.recording, p.submitting, p.presenting,
                  frameSeconds * 1000.0f - (previousSections.events + previousSections.update + previousSections.physics +
                                            previousSections.interface + previousSections.draw + previousSections.present));
      }

#if defined(ARCHIPELAGO_DEV)
      // Shaders and tuning saved while the island runs.
      for (DevEvent& change : watcher.poll()) {
        float age = std::chrono::duration<float>(std::chrono::system_clock::now() - change.savedAt).count();
        switch (change.kind) {
          case DevEvent::Kind::ShaderCompiled: {
            if (change.name == "lit" || change.name == "sky" || change.name == "atmosphere" || change.name == "finish" ||
                change.name == "water" || change.name == "clouds") {
              renderer.reloadShader(change.name, change.spirv);
            }
            if (change.name == "ui") ui.reloadShader(change.spirv);
            std::string message = std::format("Shader {} reloaded {:.2f} s after the save", change.name, age);
            notices.info(message);
            log::info("{}", message);
            break;
          }
          case DevEvent::Kind::ShaderFailed:
            notices.error(std::format("Shader {}: {}", change.name, change.message));
            log::error("Shader {}: {}", change.name, change.message);
            break;
          case DevEvent::Kind::TuningChanged:
            if (auto problem = applyTuning(tuning, readTuning(entry.files))) {
              notices.error(*problem);
              log::error("{}", *problem);
            } else {
              std::string message = std::format("Tuning reloaded {:.2f} s after the save", age);
              notices.info(message);
              log::info("{}", message);
            }
            break;
        }
      }
#endif

      // The debug menu takes the input while it's open; the island sees nothing pressed.
      driver.resolve(engineInput, seconds);
      if (engineInput.pressed(actions.toggleMenu) || (debugMenu.open() && engineInput.pressed(actions.close))) {
        debugMenu.setOpen(!debugMenu.open());
      }
      if (debugMenu.open()) {
        driver.idle(islandInput);
        debugMenu.update({engineInput.held(actions.up), engineInput.held(actions.down), engineInput.held(actions.left),
                          engineInput.held(actions.right), engineInput.pressed(actions.select), engineInput.lastDevice()},
                         seconds);
      } else {
        driver.resolve(islandInput, seconds);
      }
      driver.endFrame();
      if (settings.restartRequested) context.quit(kRestartExitCode);

      island->update(context, seconds);
      lap(sections.update);
      float simulated = settings.pausePhysics ? 0.0f : seconds * settings.physicsSpeed;
      for (int steps = clock.advance(simulated); steps > 0; --steps) world.step(clock.stepSeconds());
      if (settings.stepRequested) {
        world.step(clock.stepSeconds());
        settings.stepRequested = false;
      }
      world.setBlend(clock.blend());
      lap(sections.physics);

      VkExtent2D pixels = pixelSize(window.get());
      if (windowShowsNothing(window.get(), pixels)) {
        SDL_Delay(16);
        continue;
      }

      statsOverlay.recordFrame(frameSeconds);
      statsOverlay.setVisible(settings.showStats);
      if (settings.showStats && !monitor) monitor.emplace(stats::GpuIdentity{gpu.vendorId(), gpu.luid()});
      if (!settings.showStats && monitor) monitor.reset();
      statsOverlay.update(interval, monitor ? monitor->latest() : std::nullopt, presenter.gpuMilliseconds(), gpu.name());
      notices.update(seconds);
      ui.resize(pixels, SDL_GetWindowDisplayScale(window.get()));
      ui.update();
      lap(sections.interface);

      presenter.setLimitToDisplay(settings.limitToDisplay);
      renderer.setAntiAliasing(settings.antiAliasing);
      renderer.setFrameSeconds(seconds);
      render::Scene scene;
      island->draw(context, scene);
      if (settings.showShadowArea && scene.shadows) {
        float aspect = static_cast<float>(pixels.width) / static_cast<float>(std::max(1u, pixels.height));
        render::Renderer::ShadowArea area = render::Renderer::shadowArea(scene, aspect);
        addOutline(scene, area);
        shadowCaption.set(shadowAreaText(area));
      } else {
        shadowCaption.set("");
      }
      lap(sections.draw);
      ++frameNumber;
      presenter.present(renderer, scene, pixels, [&](VkCommandBuffer commands) { ui.render(commands, renderer.size(), frameNumber); });
      lap(sections.present);
    }
    vkDeviceWaitIdle(gpu.device());
    if (options.returnFocusTo) allowToTakeFocus(options.returnFocusTo);
    exitCode = context.exitCode();
    islandInterface.clear();
    island.reset();
  }

  if (gpu.validating() && gpu.validationErrors() > 0) {
    log::error("Vulkan validation reported {} error(s).", gpu.validationErrors());
    return 1;
  }
  return exitCode;
}

}  // namespace archipelago
