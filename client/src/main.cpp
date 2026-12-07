#include "build_contents.hpp"
#include "launcher.hpp"

#include <archipelago/core/log.hpp>
#include <archipelago/core/process.hpp>
#include <archipelago/engine/runtime.hpp>

#include <charconv>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace archipelago;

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
  --gpu <name>          prefer the GPU whose name contains this
  --validation          check rendering with Vulkan's validation layer and fail on any error
  --no-validation       skip that check (it runs by default in debug builds)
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
    window.fullscreen = arguments->fullscreen;
    window.limitToDisplay = !arguments->uncapped;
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
    std::unique_ptr<App> home = launcher::create({islandExecutable, arguments->graphicsArguments, arguments->launch});
    if (arguments->headless) return runHeadless(*home, arguments->headlessOptions);
    return runWindowed(*home, window);
  } catch (const std::exception& error) {
    log::error("{}", error.what());
    return 1;
  }
}
