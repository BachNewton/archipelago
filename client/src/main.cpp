#include "build_contents.hpp"
#include "launcher.hpp"

#include <archipelago/core/dialog.hpp>
#include <archipelago/core/log.hpp>
#include <archipelago/core/process.hpp>
#include <archipelago/engine/runtime.hpp>

#include <Velopack.hpp>

#include <charconv>
#include <cstdlib>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if defined(ARCHIPELAGO_WINDOWED_PROGRAM)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {

using namespace archipelago;

// A windowed program has no console of its own. Started from a terminal, it writes there; with
// its output piped or redirected, it writes there; otherwise its messages go nowhere.
void connectToTerminal() {
#if defined(ARCHIPELAGO_WINDOWED_PROGRAM)
  bool inherited = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN;
  if (inherited || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
  FILE* ignored = nullptr;
  freopen_s(&ignored, "CONOUT$", "w", stdout);
  freopen_s(&ignored, "CONOUT$", "w", stderr);
#endif
}

// Where islands' downloads are kept: a folder of the player's own that isn't copied between
// machines, since anything in it can be downloaded again.
std::filesystem::path cargoCache() {
  std::filesystem::path base;
#if defined(_WIN32)
  if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) base = std::filesystem::path(local) / std::string(build::studio());
#else
  if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache && *cache) {
    base = cache;
  } else if (const char* home = std::getenv("HOME")) {
    base = std::filesystem::path(home) / ".cache";
  }
#endif
  if (base.empty()) base = std::filesystem::temp_directory_path();
  return base / std::string(build::name()) / "cargo";
}

constexpr const char* kUsage = R"(Usage: archipelago [options]

Opens the launcher, which starts each island in its own window. A build with one island opens
that island directly.

  --island <slug>      open this island on its own, without the launcher
  --launch <slug>       open the launcher and start this island from it straight away
  --return-focus-to <process id>  on quitting, let that process come to the front (the launcher passes its own)
  --headless            render one frame to a PNG, with no window (the launcher, or --island)
  --frames <n>          headless: simulate this many physics steps first (default 150)
  --size <width>x<height>  headless: the picture's size (default 1280x720)
  --out <file.png>      headless: where to write the picture (default frame.png)
  --time <n>            headless: then time n more frames and report their frame times
  --stats               headless: draw the stats overlay
  --debug-menu          headless: draw the debug menu, open
  --work                headless: report the pictured frame's work, counted rather than timed, and the run's copying to the GPU
  --real-time           headless: run as in play, not waiting for the island's background work, drawing every frame
  --record <seconds>    headless: record a video of this long to --out (an .mp4; needs ffmpeg on the PATH)
  --fps <n>             headless: the video's frames a second (default 24)
  --script <file>       headless: play input from this file, timed from the start (see input_script.hpp)
  --tune <key=value>    headless: override one of the island's tuning values, e.g. blast.speed=6; repeatable
  --gpu <name>          prefer the GPU whose name contains this
  --validation          check rendering with Vulkan's validation layer and fail on any error
  --no-validation       skip that check (it runs by default in debug builds)
  --no-anti-aliasing    start without anti-aliasing (the debug menu switches it)
  --no-stats            start without the stats overlay
  --fullscreen          start in borderless fullscreen (F11 switches)
  --uncapped            don't wait for the display's refresh (the debug menu switches it)
  --list-islands       list the islands in this build
  --help                show this
)";

struct Arguments {
  std::string island;
  std::string launch;
  unsigned long returnFocusTo = 0;
  bool showStats = true;
  bool fullscreen = false;
  bool uncapped = false;
  bool headless = false;
  bool listProjects = false;
  HeadlessOptions headlessOptions;
  GraphicsOptions graphics;
  std::vector<std::string> graphicsArguments;  // passed on to the islands the launcher starts
};

int parseInt(std::string_view text, const char* what) {
  int value = 0;
  auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size() || value <= 0) {
    throw std::runtime_error(std::string("Expected a positive number for ") + what + ", got '" + std::string(text) + "'");
  }
  return value;
}

std::optional<Arguments> parse(int argc, char** argv) {
  Arguments arguments;
#ifdef NDEBUG
  arguments.graphics.validation = false;
#else
  arguments.graphics.validation = true;
#endif
  std::vector<std::string_view> args(argv + 1, argv + argc);
  for (std::size_t i = 0; i < args.size(); ++i) {
    std::string_view arg = args[i];
    auto value = [&]() -> std::string_view {
      if (i + 1 >= args.size()) throw std::runtime_error(std::string(arg) + " needs a value");
      return args[++i];
    };
    if (arg == "--help" || arg == "-h") {
      std::fputs(kUsage, stdout);
      return std::nullopt;
    } else if (arg == "--island") {
      arguments.island = value();
    } else if (arg == "--launch") {
      arguments.launch = value();
    } else if (arg == "--return-focus-to") {
      arguments.returnFocusTo = static_cast<unsigned long>(parseInt(value(), "--return-focus-to"));
    } else if (arg == "--headless") {
      arguments.headless = true;
    } else if (arg == "--frames") {
      arguments.headlessOptions.frames = parseInt(value(), "--frames");
    } else if (arg == "--size") {
      std::string_view size = value();
      std::size_t x = size.find('x');
      if (x == std::string_view::npos) throw std::runtime_error("--size takes <width>x<height>, such as 1280x720");
      arguments.headlessOptions.width = parseInt(size.substr(0, x), "--size");
      arguments.headlessOptions.height = parseInt(size.substr(x + 1), "--size");
    } else if (arg == "--out") {
      arguments.headlessOptions.output = std::string(value());
    } else if (arg == "--stats") {
      arguments.headlessOptions.showStats = true;
    } else if (arg == "--debug-menu") {
      arguments.headlessOptions.showDebugMenu = true;
    } else if (arg == "--work") {
      arguments.headlessOptions.countWork = true;
    } else if (arg == "--real-time") {
      arguments.headlessOptions.realTime = true;
    } else if (arg == "--record") {
      arguments.headlessOptions.recordSeconds = parseInt(value(), "--record");
    } else if (arg == "--fps") {
      arguments.headlessOptions.recordFramesPerSecond = parseInt(value(), "--fps");
    } else if (arg == "--script") {
      arguments.headlessOptions.inputScript = std::string(value());
    } else if (arg == "--tune") {
      std::string setting(value());
      std::size_t equals = setting.find('=');
      if (equals == std::string::npos) throw std::runtime_error("--tune takes <key>=<value>, such as blast.speed=6");
      arguments.headlessOptions.tuning.push_back(setting.substr(0, equals) + " = " + setting.substr(equals + 1));
    } else if (arg == "--time") {
      arguments.headlessOptions.timedFrames = parseInt(value(), "--time");
    } else if (arg == "--gpu") {
      arguments.graphics.gpu = value();
      arguments.graphicsArguments.insert(arguments.graphicsArguments.end(), {"--gpu", arguments.graphics.gpu});
    } else if (arg == "--validation") {
      arguments.graphics.validation = true;
      arguments.graphicsArguments.emplace_back("--validation");
    } else if (arg == "--no-validation") {
      arguments.graphics.validation = false;
      arguments.graphicsArguments.emplace_back("--no-validation");
    } else if (arg == "--no-anti-aliasing") {
      arguments.graphics.antiAliasing = false;
      arguments.graphicsArguments.emplace_back("--no-anti-aliasing");
    } else if (arg == "--uncapped") {
      arguments.uncapped = true;
    } else if (arg == "--fullscreen") {
      arguments.fullscreen = true;
    } else if (arg == "--no-stats") {
      arguments.showStats = false;
    } else if (arg == "--list-islands") {
      arguments.listProjects = true;
    } else {
      throw std::runtime_error("Unknown option " + std::string(arg) + ". Try --help.");
    }
  }
  arguments.headlessOptions.graphics = arguments.graphics;
  return arguments;
}

IslandEntry findIsland(std::string_view slug) {
  for (const IslandEntry& island : build::islands()) {
    if (island.info.slug == slug) return island;
  }
  throw std::runtime_error("This build has no island '" + std::string(slug) + "'. Try --list-islands.");
}

#if defined(ARCHIPELAGO_DEV)
// A running program can't be rebuilt over, so in a development build the launcher runs from a
// copy of the app. Returns true when this process started that copy and should end.
bool continueFromCopy(int argc, char** argv) {
  std::filesystem::path self = currentExecutable();
  std::filesystem::path built = ARCHIPELAGO_BUILT_EXECUTABLE;
  std::error_code error;
  if (!std::filesystem::equivalent(self, built, error)) return false;
  std::filesystem::path copy = built.parent_path() / "launcher" / built.filename();
  std::filesystem::create_directories(copy.parent_path());
  std::filesystem::copy_file(built, copy, std::filesystem::copy_options::overwrite_existing, error);
  if (error) throw std::runtime_error("Couldn't copy the launcher (is one already running?): " + error.message());
  std::vector<std::string> arguments{copy.string()};
  arguments.insert(arguments.end(), argv + 1, argv + argc);
  Process launcher(arguments);
  return true;
}
#endif

}  // namespace

int main(int argc, char** argv) {
  // Velopack's hook: on install, update or uninstall it does its work here and may end the process.
  Velopack::VelopackApp::Build().Run();
  connectToTerminal();
  try {
    std::optional<Arguments> arguments = parse(argc, argv);
    if (!arguments) return 0;
    if (arguments->listProjects) {
      for (const IslandEntry& island : build::islands()) {
        const char* kind = island.info.kind == IslandKind::Game ? "game" : island.info.kind == IslandKind::Demo ? "demo" : "tool";
        log::info("{}  {} ({})", island.info.slug, island.info.name, kind);
      }
      return 0;
    }

    // One island on its own: asked for, or the build's only one. Otherwise, the launcher.
    std::optional<IslandEntry> island;
    if (!arguments->island.empty()) {
      island = findIsland(arguments->island);
    } else if (build::islands().size() == 1) {
      island = build::islands().front();
    }

    WindowOptions window;
    window.title = std::string(build::name());
    window.graphics = arguments->graphics;
    window.returnFocusTo = arguments->returnFocusTo;
    window.showStats = arguments->showStats;
    window.icon = {build::window_icon, build::window_icon_size};
    window.fullscreen = arguments->fullscreen;
    window.limitToDisplay = !arguments->uncapped;
    CargoOptions cargo{std::string(build::cargo()), cargoCache()};
    window.cargo = cargo;
    arguments->headlessOptions.cargo = cargo;
    if (island) {
      window.title += " — " + std::string(island->info.name);
      if (arguments->headless) return runHeadless(*island, arguments->headlessOptions);
      return runWindowed(*island, window);
    }

#if defined(ARCHIPELAGO_DEV)
    if (!arguments->headless && continueFromCopy(argc, argv)) return 0;
    std::filesystem::path islandExecutable = ARCHIPELAGO_BUILT_EXECUTABLE;
#else
    std::filesystem::path islandExecutable = currentExecutable();
#endif
#if defined(ARCHIPELAGO_DEV)
    constexpr bool checkForUpdates = false;  // a development build is never installed
#else
    constexpr bool checkForUpdates = true;
#endif
    std::unique_ptr<App> home = launcher::create({islandExecutable, arguments->graphicsArguments, arguments->launch, checkForUpdates});
    if (arguments->headless) return runHeadless(*home, arguments->headlessOptions);
    return runWindowed(*home, window);
  } catch (const std::exception& error) {
    log::error("{}", error.what());
#if defined(ARCHIPELAGO_WINDOWED_PROGRAM)
    showErrorDialog(std::string(build::name()), std::string("Something went wrong and it has to close:\n\n") + error.what());
#endif
    return 1;
  }
}
