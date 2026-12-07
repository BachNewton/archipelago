#pragma once

#include <archipelago/engine/game.hpp>

#include <filesystem>
#include <string>

namespace archipelago {

struct GraphicsOptions {
  std::string gpu;          // part of a GPU's name to prefer; empty chooses automatically
  bool validation = false;  // run Vulkan's error checker and fail on any error it reports
};

struct WindowOptions {
  std::string title;
  std::string projectName;  // titles the game's section of the debug menu
  int width = 1280;
  int height = 720;
  GraphicsOptions graphics;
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
  std::string projectName;
  GraphicsOptions graphics;
};

// Runs a game in a window until the player quits. Returns the process exit code.
int runWindowed(Game& game, const WindowOptions& options);

// Runs a game with no window for a set number of frames, then renders the last one to a PNG.
// Returns the process exit code: nonzero if anything failed, including any validation error.
int runHeadless(Game& game, const HeadlessOptions& options);

}  // namespace archipelago
