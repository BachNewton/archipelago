#pragma once

#include <archipelago/engine/island.hpp>

#include <cstddef>
#include <span>
#include <string_view>

// What the chosen build contains, generated from its file in builds/.
namespace archipelago::build {

// The build's icon as a PNG, for the window and the launcher.
extern const unsigned char window_icon[];
extern const std::size_t window_icon_size;

std::string_view name();
std::string_view studio();
std::string_view version();
// Where updates come from: the GitHub repository whose releases hold the build's packages.
std::string_view updates();
// Where islands download their big files from: the Worker that serves them from Cloudflare R2.
std::string_view cargo();
std::span<const IslandEntry> islands();

}  // namespace archipelago::build
