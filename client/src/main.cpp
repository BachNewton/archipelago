#include "build_contents.hpp"

#include <archipelago/core/log.hpp>
#include <archipelago/engine/runtime.hpp>

#include <charconv>
#include <cstdio>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace archipelago;

constexpr const char* kUsage = R"(Usage: archipelago [options]

Opens the build's first project in a window.

  --project <slug>      open this project instead
  --headless            render one frame to a PNG, with no window
  --frames <n>          headless: simulate this many physics steps first (default 150)
  --size <width>x<height>  headless: the picture's size (default 1280x720)
  --out <file.png>      headless: where to write the picture (default frame.png)
  --time <n>            headless: then time n more frames and report their frame times
  --stats               headless: draw the stats overlay
  --debug-menu          headless: draw the debug menu, open
  --gpu <name>          prefer the GPU whose name contains this
  --validation          check rendering with Vulkan's validation layer and fail on any error
  --no-validation       skip that check (it runs by default in debug builds)
  --list-projects       list the projects in this build
  --help                show this
)";

struct Arguments {
  std::string project;
  bool headless = false;
  bool listProjects = false;
  HeadlessOptions headlessOptions;
  GraphicsOptions graphics;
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
    } else if (arg == "--project") {
      arguments.project = value();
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
    } else if (arg == "--validation") {
      arguments.graphics.validation = true;
    } else if (arg == "--no-validation") {
      arguments.graphics.validation = false;
    } else if (arg == "--list-projects") {
      arguments.listProjects = true;
    } else {
      throw std::runtime_error("Unknown option " + std::string(arg) + ". Try --help.");
    }
  }
  arguments.headlessOptions.graphics = arguments.graphics;
  return arguments;
}

const Project& findProject(std::string_view slug) {
  auto projects = build::projects();
  if (slug.empty()) return projects.front();
  for (const Project& project : projects) {
    if (project.info.slug == slug) return project;
  }
  throw std::runtime_error("This build has no project '" + std::string(slug) + "'. Try --list-projects.");
}

}  // namespace

int main(int argc, char** argv) {
  try {
    std::optional<Arguments> arguments = parse(argc, argv);
    if (!arguments) return 0;
    if (arguments->listProjects) {
      for (const Project& project : build::projects()) log::info("{}  {}", project.info.slug, project.info.name);
      return 0;
    }

    const Project& project = findProject(arguments->project);
    std::unique_ptr<Game> game = project.create();
    if (arguments->headless) {
      arguments->headlessOptions.projectName = project.info.name;
      return runHeadless(*game, arguments->headlessOptions);
    }

    WindowOptions window;
    window.title = std::string(build::name());
    window.projectName = project.info.name;
    window.graphics = arguments->graphics;
    return runWindowed(*game, window);
  } catch (const std::exception& error) {
    log::error("{}", error.what());
    return 1;
  }
}
