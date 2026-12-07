#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace archipelago::render {

// A shader's compiled SPIR-V: embedded in released builds, read from the build's files in
// development builds.
std::vector<std::uint32_t> shaderCode(std::string_view name);

}  // namespace archipelago::render
