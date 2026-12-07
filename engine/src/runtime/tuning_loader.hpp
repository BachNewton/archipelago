#pragma once

#include <archipelago/engine/island.hpp>

#include <optional>
#include <string>

namespace archipelago {

// The island's tuning file's text: from its folder in a development build, so edits show up
// without a rebuild, or else the copy the build embedded.
std::string readTuning(const IslandFiles& files);

// Sets each bound variable the file names. Returns what was wrong with the file, if anything;
// values it couldn't read keep their current value.
std::optional<std::string> applyTuning(const Tuning& tuning, const std::string& text);

}  // namespace archipelago
