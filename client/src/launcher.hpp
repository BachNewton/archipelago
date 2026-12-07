#pragma once

#include <archipelago/engine/app.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace archipelago::launcher {

struct Settings {
  std::filesystem::path islandExecutable;  // what to start each island with
  std::vector<std::string> islandArguments;  // passed on to each island, such as --validation
  std::string launchAtStart;  // an island to start straight away, if any
  bool checkForUpdates = true;  // look for a newer release of the build, and offer it
};

// The home screen: lists the build's islands and starts the chosen one in its own process,
// hiding until it ends. In a development build it first rebuilds the app, so the island always
// runs the latest code, and starts the island again when it asks to restart.
std::unique_ptr<App> create(Settings settings);

}  // namespace archipelago::launcher
