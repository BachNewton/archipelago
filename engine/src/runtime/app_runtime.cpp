// Runs an app: a window with UI documents over a plain background, and input. No 3D scene,
// physics, stats overlay or debug menu. The window is drawn only when what it shows changes.

#include <archipelago/core/log.hpp>
#include <archipelago/core/process.hpp>
#include <archipelago/engine/runtime.hpp>

#include "input/input_driver.hpp"
#include "input/input_script.hpp"
#include "render/gpu.hpp"
#include "render/png.hpp"
#include "render/presenter.hpp"
#include "render/renderer.hpp"
#include "runtime/window_icon.hpp"
#include "runtime/window_support.hpp"
#include "ui/rml_interface.hpp"
#include "ui/ui.hpp"

#include <SDL3/SDL_vulkan.h>

#include <memory>
#include <optional>
#include <string>

namespace archipelago {
namespace {

// How long an app with nothing new to draw waits for input before looking for something to do, such
// as an update downloading or an island quitting.
constexpr Sint32 kIdleWaitMilliseconds = 100;

int finish(const render::Gpu& gpu, int exitCode) {
  if (gpu.validating() && gpu.validationErrors() > 0) {
    log::error("Vulkan validation reported {} error(s).", gpu.validationErrors());
    return 1;
  }
  return exitCode;
}

}  // namespace

int runWindowed(App& app, const WindowOptions& options) {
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
    render::Presenter presenter(gpu, surface, pixelSize(window.get()));
    render::Renderer renderer(gpu, presenter.format(), presenter.extent().width > 0 ? presenter.extent() : VkExtent2D{1, 1},
                              render::Renderer::Mode::InterfaceOnly);
    ui::Ui ui(gpu, presenter.format());
    ui::RmlInterface interface(ui);
    input::Input input;
    input::InputDriver driver(window.get());
    AppContext context(input, interface, AppContext::Window{[&](bool visible) { setWindowVisible(window.get(), visible); },
                                                       [&] { return windowFocused(window.get()); }});
    app.start(context);

    Uint64 previous = SDL_GetTicksNS();
    std::uint64_t frameNumber = 0;
    bool running = true;
    bool idle = false;          // the last pass drew nothing new
    bool windowChanged = true;  // the window needs drawing again, whatever the interface shows
    std::optional<glm::vec3> drawnBackground;
    while (running && !context.quitRequested()) {
      if (idle) SDL_WaitEventTimeout(nullptr, kIdleWaitMilliseconds);
      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) running = false;
        if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST) windowChanged = true;
        handleFullscreenKeys(event, window.get());
        // A button still down from another window, such as an island that just quit, isn't a new press.
        if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) driver.block(input);
        if (isMouseEvent(event)) ui.handleMouse(event, SDL_GetWindowPixelDensity(window.get()));
        driver.handle(event);
      }
      Uint64 now = SDL_GetTicksNS();
      float seconds = static_cast<float>(now - previous) / 1e9f;
      previous = now;

      driver.resolve(input, seconds);
      driver.endFrame();
      app.update(context, seconds);

      VkExtent2D pixels = pixelSize(window.get());
      if (windowShowsNothing(window.get(), pixels)) {
        windowChanged = true;
        idle = true;
        continue;
      }
      ui.resize(pixels, SDL_GetWindowDisplayScale(window.get()));
      ui.update();
      glm::vec3 background = app.background();
      bool interfaceChanged = ui.prepare(pixels);
      idle = !interfaceChanged && !windowChanged && drawnBackground == background;
      if (idle) continue;
      render::Scene scene;
      scene.skyColor = background;
      ++frameNumber;
      bool shown =
          presenter.present(renderer, scene, pixels, [&](VkCommandBuffer commands) { ui.render(commands, renderer.size(), frameNumber); });
      windowChanged = !shown;
      drawnBackground = background;
    }
    vkDeviceWaitIdle(gpu.device());
    if (options.returnFocusTo) allowToTakeFocus(options.returnFocusTo);
    exitCode = context.exitCode();
  }
  return finish(gpu, exitCode);
}

int runHeadless(App& app, const HeadlessOptions& options) {
  render::Gpu gpu({.validation = options.graphics.validation, .preferredGpu = options.graphics.gpu});
  gpu.createDevice(VK_NULL_HANDLE);
  constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_SRGB;
  VkExtent2D size{static_cast<std::uint32_t>(options.width), static_cast<std::uint32_t>(options.height)};
  {
    render::Renderer renderer(gpu, kFormat, size, render::Renderer::Mode::InterfaceOnly);
    ui::Ui ui(gpu, kFormat);
    ui.resize(size, 1.0f);
    ui::RmlInterface interface(ui);
    input::Input input;  // nothing is pressed, unless a script plays it
    std::optional<input::InputScript> script;
    if (!options.inputScript.empty()) script = input::InputScript::read(options.inputScript);
    AppContext context(input, interface, AppContext::Window{});
    app.start(context);
    constexpr float kStep = 1.0f / 60.0f;
    for (int frame = 0; frame < options.frames && !context.quitRequested(); ++frame) {
      if (script) script->apply(input, frame * kStep, kStep);
      app.update(context, kStep);
      ui.update();  // each frame, as in a window, so what the app does next sees the layout
    }
    ui.update();
    render::Scene scene;
    scene.skyColor = app.background();
    render::Pixels pixels = renderer.capture(scene, [&](VkCommandBuffer commands) { ui.render(commands, size, 1); });
    render::writePng(options.output, pixels);
    log::info("Rendered frame {} ({}x{}) to {}", options.frames, options.width, options.height, options.output.string());
  }
  if (gpu.validating() && gpu.validationErrors() == 0) log::info("Vulkan validation: no errors.");
  return finish(gpu, 0);
}

}  // namespace archipelago
