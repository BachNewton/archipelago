// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0. If a copy of
// the MPL was not distributed with this file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Rune Skovbo Johansen's erosion filter and Phacelle noise, copyright (c) 2025 Rune Skovbo Johansen
// (https://www.shadertoy.com/view/wXcfWn, https://blog.runevision.com), carried into C++ for the
// Procedural Generation Lab.

#pragma once

#include <glm/vec2.hpp>

#include <cstdint>

namespace archipelago::proclab {

// How gullies are carved: their sizes, and where and how strongly they show.
struct ErosionShape {
  float cell = 160.0f;          // meters across the largest gullies; each octave's are half the last's
  int octaves = 5;
  float gullyWeight = 0.5f;     // how deep gullies are cut against how much ridges and creases stand out
  float detail = 1.5f;          // lower keeps the finer gullies to the steeper slopes
  float normalization = 0.5f;   // how evenly deep gullies are where their stripes meet at angles
  float onset = 2.0f;           // how steep a slope must be, in its rise per meter, for gullies to show fully: 1 over this
  float ridgeRounding = 0.1f;   // how rounded ridges' tops are, as a share of a gully's slope
  float creaseRounding = 0.3f;  // how rounded gullies' bottoms are
  float assumedSlope = 0.6f;    // the slope gullies are laid along, rise per meter, so they don't follow
  float assumedShare = 0.5f;    // the land's own slope only: how much of this replaces that
  float ridgeOnset = 2.0f;      // how steep a slope must be for its gullies and spurs to be told apart: 1 over this
  float ridgeOctaveOnset = 1.5f;  // how far into each finer octave's gullies they're told apart
};

// What erosion makes of a point: its change in height, and whether it's in a gully or on a spur.
struct Carving {
  float height = 0.0f;  // meters
  float ridge = 0.0f;   // -1 in a gully's bottom, 1 on a spur's crest, 0 between or where neither shows
};

// What erosion makes of a point (in meters) on land that rises
// along `slope` there (rise per meter along x and z). `fadeTarget` says what the land is there, from
// -1 in a valley to 1 on a ridge, which flat ground is carried toward: ridges sharpened, valleys
// deepened. `strength` is the largest gullies' depth in meters, each octave's half the last's.
Carving erode(glm::vec2 p, glm::vec2 slope, float fadeTarget, float strength, const ErosionShape& shape, std::uint32_t seed);

}  // namespace archipelago::proclab
