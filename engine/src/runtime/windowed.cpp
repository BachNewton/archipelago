#include <archipelago/core/log.hpp>
#include <archipelago/engine/runtime.hpp>

#include "input/input_driver.hpp"
#include "render/gpu.hpp"
#include "render/presenter.hpp"
#include "render/renderer.hpp"
#include "runtime/engine_options.hpp"
#include "runtime/fixed_step.hpp"
#include "stats/system_monitor.hpp"
#include "ui/debug_menu.hpp"
#include "ui/stats_overlay.hpp"
#include "ui/ui.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <memory>
#include <string>

namespace archipelago {
namespace {

struct SdlSession {
  SdlSession() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) throw std::runtime_error(std::string("Starting SDL: ") + SDL_GetError());
  }
  ~SdlSession() { SDL_Quit(); }
};

struct WindowDeleter {
  void operator()(SDL_Window* window) const { SDL_DestroyWindow(window); }
};

// The time between the refreshes of the display the window is on, or 0 if unknown.
float displayInterval(SDL_Window* window) {
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  return mode && mode->refresh_rate > 0.0f ? 1.0f / mode->refresh_rate : 0.0f;
}

VkExtent2D pixelSize(SDL_Window* window) {
  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(window, &width, &height);
  return {static_cast<std::uint32_t>(std::max(width, 0)), static_cast<std::uint32_t>(std::max(height, 0))};
}

bool isMouseEvent(const SDL_Event& event) {
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      return true;
    default:
      return false;
  }
}

// The engine's own actions: the debug menu's, which work in every game.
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

int runWindowed(Game& game, const WindowOptions& options) {
  SdlSession sdl;
  std::unique_ptr<SDL_Window, WindowDeleter> window(SDL_CreateWindow(
      options.title.c_str(), options.width, options.height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
  if (!window) throw std::runtime_error(std::string("Opening the window: ") + SDL_GetError());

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

  {
    render::Presenter presenter(gpu, surface, pixelSize(window.get()));
    render::Renderer renderer(gpu, presenter.format(), presenter.extent().width > 0 ? presenter.extent() : VkExtent2D{1, 1});
    ui::Ui ui(gpu, presenter.format());
    stats::SystemMonitor monitor({gpu.vendorId(), gpu.luid()});

    physics::World world;
    input::Input gameInput;
    input::Input engineInput;
    EngineActions actions(engineInput);
    input::InputDriver driver(window.get());

    EngineSettings settings;
    DebugOptions debug;
    addEngineOptions(debug, settings, options.projectName);
    GameContext context(world, gameInput, debug);
    game.start(context);

    ui::StatsOverlay statsOverlay(ui.context());
    ui::DebugMenu debugMenu(ui.context(), debug);
    debugMenu.setOpen(false);

    FixedStepClock clock(1.0f / game.physicsStepsPerSecond());
    FrameTimeSmoother smoother;
    Uint64 previous = SDL_GetTicksNS();
    std::uint64_t frameNumber = 0;
    bool running = true;
    while (running && !context.quitRequested()) {
      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) running = false;
        // F11 and Alt+Enter switch between a window and borderless fullscreen, in every game.
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
            (event.key.scancode == SDL_SCANCODE_F11 ||
             (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT)))) {
          bool fullscreen = SDL_GetWindowFlags(window.get()) & SDL_WINDOW_FULLSCREEN;
          SDL_SetWindowFullscreen(window.get(), !fullscreen);
        }
        if (debugMenu.open() && isMouseEvent(event)) ui.handleMouse(event, SDL_GetWindowPixelDensity(window.get()));
        driver.handle(event);
      }

      Uint64 now = SDL_GetTicksNS();
      float frameSeconds = static_cast<float>(now - previous) / 1e9f;
      previous = now;
      float interval = displayInterval(window.get());
      float seconds = smoother.next(frameSeconds, interval);

      // The debug menu takes the input while it's open; the game sees nothing pressed.
      driver.resolve(engineInput, seconds);
      if (engineInput.pressed(actions.toggleMenu) || (debugMenu.open() && engineInput.pressed(actions.close))) {
        debugMenu.setOpen(!debugMenu.open());
      }
      if (debugMenu.open()) {
        driver.idle(gameInput);
        debugMenu.update({engineInput.held(actions.up), engineInput.held(actions.down), engineInput.held(actions.left),
                          engineInput.held(actions.right), engineInput.pressed(actions.select), engineInput.lastDevice()},
                         seconds);
      } else {
        driver.resolve(gameInput, seconds);
      }
      driver.endFrame();

      game.update(context, seconds);
      float simulated = settings.pausePhysics ? 0.0f : seconds * settings.physicsSpeed;
      for (int steps = clock.advance(simulated); steps > 0; --steps) world.step(clock.stepSeconds());
      if (settings.stepRequested) {
        world.step(clock.stepSeconds());
        settings.stepRequested = false;
      }
      world.setBlend(clock.blend());

      VkExtent2D pixels = pixelSize(window.get());
      if (pixels.width == 0 || pixels.height == 0 || (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MINIMIZED)) {
        SDL_Delay(16);
        continue;
      }

      statsOverlay.recordFrame(frameSeconds);
      statsOverlay.setVisible(settings.showStats);
      statsOverlay.update(interval, monitor.latest(), presenter.gpuMilliseconds(), gpu.name());
      ui.resize(pixels, SDL_GetWindowDisplayScale(window.get()));
      ui.update();

      presenter.setLimitToDisplay(settings.limitToDisplay);
      render::Scene scene;
      game.draw(context, scene);
      ++frameNumber;
      presenter.present(renderer, scene, pixels, [&](VkCommandBuffer commands) { ui.render(commands, renderer.size(), frameNumber); });
    }
    vkDeviceWaitIdle(gpu.device());
  }

  if (gpu.validating() && gpu.validationErrors() > 0) {
    log::error("Vulkan validation reported {} error(s).", gpu.validationErrors());
    return 1;
  }
  return 0;
}

}  // namespace archipelago
