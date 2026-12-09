#include "shore.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

namespace archipelago::skerry {
namespace {

// The ground is a grid of this many meters each way, this many meters between points.
constexpr float kExtent = 220.0f;
constexpr float kSpacing = 0.5f;
// The way the ice moved over the rock, northwest to southeast, which stretched every dome along it.
const glm::vec2 kIceFlow = glm::normalize(glm::vec2(1.0f, -0.55f));

std::uint32_t hash(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8da6b343u ^ static_cast<std::uint32_t>(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
  h ^= h >> 13;
  h *= 0x5bd1e995u;
  h ^= h >> 15;
  return h;
}

float random(std::int32_t x, std::int32_t y, std::uint32_t seed) { return static_cast<float>(hash(x, y, seed) & 0xFFFFFF) / 16777215.0f; }

// Smooth noise from -1 to 1, about one bump per unit.
float noise(float x, float y, std::uint32_t seed) {
  float fx = std::floor(x), fy = std::floor(y);
  auto ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy);
  float tx = x - fx, ty = y - fy;
  tx = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
  ty = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
  float a = random(ix, iy, seed), b = random(ix + 1, iy, seed);
  float c = random(ix, iy + 1, seed), d = random(ix + 1, iy + 1, seed);
  return (a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty) * 2.0f - 1.0f;
}

// Noise in layers, each half the size and half the height of the one before.
float layered(float x, float y, int layers, std::uint32_t seed) {
  float total = 0.0f, amplitude = 1.0f;
  for (int i = 0; i < layers; ++i) {
    total += noise(x, y, seed + static_cast<std::uint32_t>(i)) * amplitude;
    x *= 2.03f;
    y *= 2.03f;
    amplitude *= 0.5f;
  }
  return total;
}

float smoothstep(float edge0, float edge1, float x) {
  float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// A grid of points over a square, turned into triangles. `keep` decides, per triangle from the
// middle of its corners, whether it belongs to this mesh.
std::shared_ptr<const render::Mesh> grid(glm::vec2 center, float extent, float spacing, const std::function<float(float, float)>& height,
                                         const std::function<bool(float, float)>& keep) {
  auto mesh = std::make_shared<render::Mesh>();
  int count = static_cast<int>(extent / spacing) + 1;
  float start = -extent * 0.5f;
  mesh->vertices.reserve(static_cast<std::size_t>(count) * static_cast<std::size_t>(count));
  for (int j = 0; j < count; ++j) {
    for (int i = 0; i < count; ++i) {
      float x = center.x + start + static_cast<float>(i) * spacing;
      float z = center.y + start + static_cast<float>(j) * spacing;
      float h = height(x, z);
      float e = spacing * 0.5f;
      glm::vec3 normal = glm::normalize(glm::vec3(height(x - e, z) - height(x + e, z), 2.0f * e, height(x, z - e) - height(x, z + e)));
      mesh->vertices.push_back({{x, h, z}, normal, {x * 0.25f, z * 0.25f}});
    }
  }
  auto at = [count](int i, int j) { return static_cast<std::uint32_t>(j * count + i); };
  for (int j = 0; j + 1 < count; ++j) {
    for (int i = 0; i + 1 < count; ++i) {
      float x = center.x + start + (static_cast<float>(i) + 0.5f) * spacing;
      float z = center.y + start + (static_cast<float>(j) + 0.5f) * spacing;
      if (!keep(x, z)) continue;
      // Counter-clockwise seen from above.
      mesh->indices.insert(mesh->indices.end(), {at(i, j), at(i, j + 1), at(i + 1, j + 1), at(i, j), at(i + 1, j + 1), at(i + 1, j)});
    }
  }
  return mesh;
}

}  // namespace

Shore::Shore() {
  // Granite domes along the shore, rounded and stretched by the ice; fewer and lower where the cove is.
  std::uint32_t seed = 7;
  for (int i = 0; i < 70; ++i) {
    float x = (random(i, 0, seed) - 0.5f) * kExtent * 0.95f;
    float z = -12.0f + random(i, 1, seed) * 70.0f;
    float size = 5.0f + random(i, 2, seed) * 16.0f;
    float height = (0.6f + random(i, 3, seed) * 1.4f) * std::sqrt(size) * 0.55f;
    domes_.push_back({x, z, size * 1.6f, size, height});
  }

  rock_ = grid({0.0f, 0.0f}, kExtent, kSpacing, [this](float x, float z) { return rockHeight(x, z); },
               [](float, float) { return true; });
  sand_ = grid({0.0f, 0.0f}, kExtent, kSpacing, [this](float x, float z) { return sandHeight(x, z); },
               [this](float x, float z) { return sandiness(x, z) > 0.01f; });

  // Low islands across the water: skerries near, wooded islands further out, in their own grids.
  struct Island {
    glm::vec2 center;
    float radius, height;
  };
  const Island islands[] = {
      {{-60.0f, -150.0f}, 14.0f, 2.2f}, {{90.0f, -230.0f}, 22.0f, 3.5f},  {{-260.0f, -420.0f}, 70.0f, 9.0f},
      {{240.0f, -600.0f}, 110.0f, 14.0f}, {{-40.0f, -900.0f}, 160.0f, 16.0f}, {{620.0f, -1100.0f}, 140.0f, 12.0f},
  };
  std::uint32_t islandSeed = 40;
  for (const Island& island : islands) {
    float spacing = std::max(0.5f, island.radius / 40.0f);
    std::uint32_t s = islandSeed++;
    auto islandHeight = [island, s](float x, float z) {
      glm::vec2 offset = glm::vec2(x, z) - island.center;
      glm::vec2 stretched(glm::dot(offset, kIceFlow) / 1.4f, glm::dot(offset, glm::vec2(-kIceFlow.y, kIceFlow.x)));
      float r = glm::length(stretched) / island.radius;
      float shape = 1.0f - r * r;
      float lumps = layered(x / (island.radius * 0.5f), z / (island.radius * 0.5f), 4, s) * 0.35f;
      return (shape + lumps) * island.height - 1.0f;
    };
    islands_.push_back(grid(island.center, island.radius * 3.2f, spacing, islandHeight,
                            [&islandHeight](float x, float z) { return islandHeight(x, z) > -3.0f; }));
  }
}

// Where the sea meets the rock along the shore, as a distance in z: it wanders, and bends inland
// into the cove around x = -6.
static float waterline(float x) {
  float cove = (x + 6.0f) / 11.0f;
  return std::sin(x * 0.045f) * 4.0f + layered(x * 0.02f, 3.7f, 3, 11) * 6.0f + 10.0f * std::exp(-cove * cove);
}

float Shore::sandiness(float x, float z) const {
  // The cove's sand: across the bay, and from under the water up to where the rock rises behind.
  float across = (x + 6.0f) / 13.0f;
  float inland = z - waterline(x);
  float up = 1.0f - smoothstep(6.0f, 16.0f, inland + layered(x * 0.15f, 0.0f, 2, 91) * 2.5f);
  return std::exp(-across * across * across * across) * up;
}

float Shore::height(float x, float z) const {
  float rock = rockHeight(x, z);
  return sandiness(x, z) > 0.01f ? std::max(rock, sandHeight(x, z)) : rock;
}

float Shore::rockHeight(float x, float z) const {
  // Depth grows out to sea and levels off.
  float inland = z - waterline(x);
  float ground = inland > 0.0f ? inland * 0.1f : std::max(inland * 0.18f, -8.0f + inland * 0.01f);
  ground += layered(x * 0.04f, z * 0.04f, 5, 23) * 0.8f;

  // The domes: rock pushed up in smooth humps, the highest one at each point; none in the cove.
  float coveAcross = (x + 6.0f) / 17.0f;
  float open = 1.0f - std::exp(-coveAcross * coveAcross * coveAcross * coveAcross) * (1.0f - smoothstep(14.0f, 30.0f, inland));
  float rock = -100.0f;
  for (const Dome& dome : domes_) {
    glm::vec2 offset(x - dome.x, z - dome.z);
    float along = glm::dot(offset, kIceFlow) / dome.length;
    float across = glm::dot(offset, glm::vec2(-kIceFlow.y, kIceFlow.x)) / dome.width;
    float r2 = along * along + across * across;
    if (r2 >= 1.0f) continue;
    float bump = (1.0f - r2) * (1.0f - r2);
    rock = std::max(rock, ground * 0.6f + bump * dome.height * open);
  }
  // Under the cove the rock dips below the sand.
  float sand = sandiness(x, z);
  return std::max(ground, rock) - sand * 2.0f;
}

float Shore::sandHeight(float x, float z) const {
  // A smooth, gentle slope from under the water up the beach, steeper below the water.
  float inland = z - waterline(x);
  float beach = inland * (inland > 0.0f ? 0.07f : 0.12f) + layered(x * 0.08f, z * 0.08f, 2, 57) * 0.06f;
  return std::max(beach, -8.0f) - (1.0f - sandiness(x, z)) * 2.0f;
}

}  // namespace archipelago::skerry
