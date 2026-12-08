#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace archipelago::render {

// Rock's bumps, worked out once: smooth noise over a cube of kRockNoisePeriod noise cells that
// repeats seamlessly, at kRockNoiseSize texels on a side. Each texel holds the noise's slope (x, y,
// z) and its height (w), so drawing reads both in one lookup. They're stored as bytes, a fraction
// of kRockNoiseRange from -1 to 1: small texels make drawing faster, and bumps need no more precision.
constexpr std::uint32_t kRockNoiseSize = 128;
constexpr std::uint32_t kRockNoisePeriod = 16;
constexpr std::uint32_t kRockNoiseLevels = 8;  // the full cube, then each half the size of the last, down to 1
constexpr glm::vec4 kRockNoiseRange{3.6f, 3.6f, 3.6f, 1.3f};  // the largest slope and height; lit.slang has the same

// Every level's texels, the largest first; each level averages the one before, 2x2x2 to a texel.
std::vector<std::int8_t> makeRockNoise();

}  // namespace archipelago::render
