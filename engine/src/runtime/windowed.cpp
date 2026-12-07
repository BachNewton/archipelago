#include <archipelago/core/log.hpp>
#include <archipelago/core/process.hpp>
#include <archipelago/engine/runtime.hpp>

#include "input/input_driver.hpp"
#include "render/gpu.hpp"
#include "render/presenter.hpp"
#include "render/renderer.hpp"
#include "runtime/engine_options.hpp"
#include "runtime/fixed_step.hpp"
#include "runtime/tuning_loader.hpp"
#include "runtime/window_support.hpp"
#include "stats/system_monitor.hpp"
#include "ui/debug_menu.hpp"
#include "ui/rml_interface.hpp"
#include "ui/notices.hpp"
#include "ui/stats_overlay.hpp"
#include "ui/ui.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <string>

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

}  // namespace

int runWindowed(const IslandEntry& entry, const WindowOptions& options) {
  SdlSession sdl;
  std::unique_ptr<SDL_Window, WindowDeleter> window(SDL_CreateWindow(
      options.title.c_str(), options.width, options.height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
  if (!window) throw std::runtime_error(std::string("Opening the window: ") + SDL_GetError());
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
    render::Presenter presenter(gpu, surface, pixelSize(window.get()));
    render::Renderer renderer(gpu, presenter.format(), presenter.extent().width > 0 ? presenter.extent() : VkExtent2D{1, 1});
    ui::Ui ui(gpu, presenter.format());
    stats::SystemMonitor monitor({gpu.vendorId(), gpu.luid()});

    physics::World world;
    input::Input islandInput;
    input::Input engineInput;
    EngineActions actions(engineInput);
    input::InputDriver driver(window.get());

    EngineSettings settings;
    DebugOptions debug;
    Tuning tuning;
    ui::StatsOverlay statsOverlay(ui.context());
    ui::Notices notices(ui.context());
    ui::RmlInterface islandInterface(ui.context());
    IslandContext context({islandInput, islandInterface, AppContext::Window{[&](bool visible) { setWindowVisible(window.get(), visible); },
                                                                     [&] { return windowFocused(window.get()); }}},
                        world, debug, tuning);

    addEngineOptions(debug, settings, std::string(entry.info.name));
    std::unique_ptr<Island> island = entry.create();
    island->start(context);
    if (auto problem = applyTuning(tuning, readTuning(entry.files))) notices.error(*problem);
    ui::DebugMenu debugMenu(ui.context(), debug);
    debugMenu.setOpen(false);

#if defined(ARCHIPELAGO_DEV)
    DevWatcher watcher(std::string(entry.files.folder), ARCHIPELAGO_ENGINE_SHADER_DIR);
#endif

    FixedStepClock clock(1.0f / island->physicsStepsPerSecond());
    FrameTimeSmoother smoother;
    Uint64 previous = SDL_GetTicksNS();
    std::uint64_t frameNumber = 0;
    bool running = true;
    while (running && !context.quitRequested()) {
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

#if defined(ARCHIPELAGO_DEV)
      // Shaders and tuning saved while the island runs.
      for (DevEvent& change : watcher.poll()) {
        float age = std::chrono::duration<float>(std::chrono::system_clock::now() - change.savedAt).count();
        switch (change.kind) {
          case DevEvent::Kind::ShaderCompiled: {
            if (change.name == "lit") renderer.reloadShader(change.spirv);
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
      float simulated = settings.pausePhysics ? 0.0f : seconds * settings.physicsSpeed;
      for (int steps = clock.advance(simulated); steps > 0; --steps) world.step(clock.stepSeconds());
      if (settings.stepRequested) {
        world.step(clock.stepSeconds());
        settings.stepRequested = false;
      }
      world.setBlend(clock.blend());

      VkExtent2D pixels = pixelSize(window.get());
      if (windowShowsNothing(window.get(), pixels)) {
        SDL_Delay(16);
        continue;
      }

      statsOverlay.recordFrame(frameSeconds);
      statsOverlay.setVisible(settings.showStats);
      statsOverlay.update(interval, monitor.latest(), presenter.gpuMilliseconds(), gpu.name());
      notices.update(seconds);
      ui.resize(pixels, SDL_GetWindowDisplayScale(window.get()));
      ui.update();

      presenter.setLimitToDisplay(settings.limitToDisplay);
      render::Scene scene;
      island->draw(context, scene);
      ++frameNumber;
      presenter.present(renderer, scene, pixels, [&](VkCommandBuffer commands) { ui.render(commands, renderer.size(), frameNumber); });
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
