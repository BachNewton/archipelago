// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0. If a copy of
// the MPL was not distributed with this file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Rune Skovbo Johansen's erosion filter and Phacelle noise, copyright (c) 2025 Rune Skovbo Johansen
// (https://www.shadertoy.com/view/wXcfWn, https://blog.runevision.com), carried into C++ for the
// Procedural Generation Lab.

#include "erosion.hpp"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>

namespace archipelago::proclab {
namespace {

constexpr float kTau = 6.2831853f;

float clamp01(float t) { return std::clamp(t, 0.0f, 1.0f); }

// 1 - (1 - t)^power: shapes a mask's rise.
float powInv(float t, float power) { return 1.0f - std::pow(1.0f - clamp01(t), power); }

// Rises fast and eases into 1.
float easeOut(float t) {
  float v = 1.0f - clamp01(t);
  return 1.0f - v * v;
}

// t, its start rounded off over `smoothing`.
float smoothStart(float t, float smoothing) {
  if (t >= smoothing) return t - 0.5f * smoothing;
  return 0.5f * t * t / smoothing;
}

// A cell's point, somewhere within half a cell of its corner on each axis.
glm::vec2 jitter(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  std::uint32_t h = seed * 0x9E3779B1u;
  h ^= static_cast<std::uint32_t>(x) * 0x85EBCA77u;
  h = (h << 13) | (h >> 19);
  h ^= static_cast<std::uint32_t>(y) * 0xC2B2AE3Du;
  h ^= h >> 16;
  h *= 0x7FEB352Du;
  h ^= h >> 15;
  h *= 0x846CA68Bu;
  h ^= h >> 16;
  return glm::vec2(static_cast<float>(h & 0xFFFFu), static_cast<float>(h >> 16)) / 65535.0f - 0.5f;
}

// Phacelle noise: stripes running along `along` (a unit direction), from waves blended between the
// cells around p, each centered on its cell's point. Gives the blended cosine and sine, brought
// toward a length of 1 so the stripes are as deep everywhere, and the direction across the stripes
// scaled to their rate of change, which times the sine is the cosine's slope.
glm::vec4 phacelle(glm::vec2 p, glm::vec2 along, float normalization, std::uint32_t seed) {
  glm::vec2 across = glm::vec2(-along.y, along.x) * kTau;
  constexpr float kOffset = 0.25f * kTau;
  glm::vec2 corner = glm::floor(p);
  glm::vec2 f = p - corner;
  auto cx = static_cast<std::int32_t>(corner.x), cy = static_cast<std::int32_t>(corner.y);
  glm::vec2 waves(0.0f);
  float weights = 0.0f;
  for (int j = -1; j <= 2; ++j) {
    for (int i = -1; i <= 2; ++i) {
      glm::vec2 fromPoint = f - glm::vec2(static_cast<float>(i), static_cast<float>(j)) - jitter(cx + i, cy + j, seed);
      // A bell, 1 at the cell's point and 0 a cell and a half away, past which no point of a cell
      // outside these 4 by 4 can be.
      float weight = std::max(0.0f, std::exp(-2.0f * glm::dot(fromPoint, fromPoint)) - 0.01111f);
      weights += weight;
      float phase = glm::dot(fromPoint, across) + kOffset;
      waves += glm::vec2(std::cos(phase), std::sin(phase)) * weight;
    }
  }
  waves /= weights;
  float length = std::max(1.0f - normalization, glm::length(waves));
  waves /= length;
  return {waves.x, waves.y, across.x, across.y};
}

}  // namespace

Carving erode(glm::vec2 p, glm::vec2 slope, float fadeTarget, float strength, const ErosionShape& shape, std::uint32_t seed) {
  fadeTarget = std::clamp(fadeTarget, -1.0f, 1.0f);
  float frequency = 1.0f / shape.cell;
  float steepness = std::max(glm::length(slope), 1e-6f);
  // Gullies show where the land slopes, fading out toward flat ridge tops and valley floors.
  float rounding = std::lerp(shape.creaseRounding, shape.ridgeRounding, clamp01(fadeTarget + 0.5f));
  float mask = easeOut(smoothStart(steepness * shape.onset, rounding * shape.onset));
  // The slope the gullies run down: the land's, partly replaced by a typical eroded slope, and each
  // octave's gullies added to it for the next, unmasked, so finer gullies run down coarser ones.
  glm::vec2 gullySlope = glm::mix(slope, slope / steepness * shape.assumedSlope, shape.assumedShare);
  glm::vec3 change(0.0f);  // height, and its slope along x and z
  // Gully or spur, from the finest octave whose gullies still show where the land slopes.
  float ridgeMask = easeOut(steepness * shape.ridgeOnset);
  float ridge = fadeTarget;
  for (int octave = 0; octave < shape.octaves; ++octave) {
    glm::vec2 down = glm::length(gullySlope) > 1e-9f ? glm::normalize(gullySlope) : glm::vec2(1.0f, 0.0f);
    glm::vec4 wave = phacelle(p * frequency, down, shape.normalization, seed);
    // Per meter, since p was scaled; and turned to point downhill.
    glm::vec2 across = glm::vec2(wave.z, wave.w) * -frequency;
    // Only the sine's sign, so finer gullies run straight down a coarser gully's sides rather than
    // bending where it flattens.
    gullySlope += (wave.y < 0.0f ? -1.0f : 1.0f) * across * strength * shape.gullyWeight;
    // Height offset from -1 to 1, and its slope along x and z; and how steep the gullies' sides are
    // here, from 0 to 1.
    glm::vec3 gullies(wave.x, wave.y * across.x, wave.y * across.y);
    float sloping = std::abs(wave.y);
    glm::vec3 faded = glm::mix(glm::vec3(fadeTarget, 0.0f, 0.0f), gullies * shape.gullyWeight, mask);
    change += faded * strength;
    fadeTarget = faded.x;
    ridge = std::lerp(ridge, gullies.x, ridgeMask);
    ridgeMask *= easeOut(sloping * shape.ridgeOctaveOnset);
    float octaveRounding = std::lerp(shape.creaseRounding, shape.ridgeRounding, clamp01(wave.x + 0.5f));
    mask = powInv(mask, shape.detail) * easeOut(smoothStart(sloping * shape.onset, octaveRounding * shape.onset));
    strength *= 0.5f;
    frequency *= 2.0f;
  }
  return {change.x, ridge * (1.0f - ridgeMask)};
}

}  // namespace archipelago::proclab
