#pragma once

#include <archipelago/engine/game.hpp>

#include <span>
#include <string_view>

// What the chosen build contains, generated from its file in builds/.
namespace archipelago::build {

std::string_view name();
std::span<const Project> projects();

}  // namespace archipelago::build
