#pragma once

#include <archipelago/engine/app.hpp>
#include <archipelago/engine/island.hpp>

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace archipelago {

struct GraphicsOptions {
  std::string gpu;          // part of a GPU's name to prefer; empty chooses automatically
  bool validation = false;  // run Vulkan's error checker and fail on any error it reports
  bool antiAliasing = true;  // false starts every island without anti-aliasing (see Island::antiAliasing)
};

// Where an island's downloads come from and where they're kept.
struct CargoOptions {
  std::string address;          // the Worker serving them, such as https://archipelago.example.workers.dev
  std::filesystem::path cache;  // a folder of the player's own, kept between runs
};

struct WindowOptions {
  std::string title;
  std::span<const unsigned char> icon;  // a PNG for the window's title bar and taskbar button
  unsigned long returnFocusTo = 0;  // a process to hand the front to on quitting, such as the launcher
  bool showStats = true;            // start with the stats overlay showing
  bool fullscreen = false;          // start in borderless fullscreen
  bool limitToDisplay = true;       // frames wait for the display's refresh
  int width = 1600;
  int height = 900;
  GraphicsOptions graphics;
  CargoOptions cargo;
};

struct HeadlessOptions {
  int width = 1280;
  int height = 720;
  int frames = 150;  // physics steps simulated before the picture is taken
  std::filesystem::path output = "frame.png";
  // When above zero, then also times this many more frames, each simulated and drawn in turn,
  // and reports their frame times. The GPU finishes each frame before the next one starts, so
  // these are slower than the same frames in a window.
  int timedFrames = 0;
  bool showStats = false;      // draw the stats overlay, fed with the timed frames if any
  bool showDebugMenu = false;  // draw the debug menu, open
  // Also reports the work the pictured frame asks for, counted rather than timed: draws, shapes,
  // triangles and shader runs for each pass, GPU memory, and physics bodies. The same frame counts
  // the same every run, however busy the machine is, so versions can be compared without timing.
  bool countWork = false;
  // Runs the island as it runs in play rather than waiting for its background work (see
  // IslandContext::realTime), drawing every simulated frame, so `countWork` also counts what the
  // frames copy to the GPU as the island's work lands.
  bool realTime = false;
  // When above zero, records this many seconds to a video at `output` instead of one picture,
  // starting after the simulated frames, at this many frames a second.
  double recordSeconds = 0.0;
  int recordFramesPerSecond = 24;
  // Input played from a file, its times counted from the start of the run (so a recording that
  // should start with it wants frames = 0); see InputScript for its form. Without one, nothing
  // is pressed.
  std::filesystem::path inputScript;
  // Tuning values that override the island's file, each "key = value" as the file would put it.
  std::vector<std::string> tuning;
  GraphicsOptions graphics;
  CargoOptions cargo;
};

// Runs an island in a window until it quits, first downloading any of its files it doesn't have yet,
// with progress shown. Returns the process exit code: the island's own, or
// nonzero if anything failed, including any validation error.
int runWindowed(const IslandEntry& island, const WindowOptions& options);

// Runs an island with no window for a set number of frames, then renders the last one to a PNG.
// Any of its files it doesn't have yet are downloaded first.
// Returns the process exit code: nonzero if anything failed, including any validation error.
int runHeadless(const IslandEntry& island, const HeadlessOptions& options);

// The same for an app, such as the launcher: a window with its interface and nothing else.
int runWindowed(App& app, const WindowOptions& options);
int runHeadless(App& app, const HeadlessOptions& options);

// The exit code of an island that asks to be started again with the latest code: F5, or the debug
// menu, in a development build. The launcher rebuilds and starts it again.
inline constexpr int kRestartExitCode = 75;

}  // namespace archipelago
