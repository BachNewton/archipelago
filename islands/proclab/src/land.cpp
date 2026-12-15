#include "land.hpp"

#include <algorithm>
#include <cmath>
#include <thread>

namespace archipelago::proclab {
namespace {

float smoothstep(float edge0, float edge1, float x) {
  float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// A well-mixed number from a grid point and a seed: the same inputs always give the same number.
std::uint32_t hash(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  std::uint32_t h = seed * 0x9E3779B1u;
  h ^= static_cast<std::uint32_t>(x) * 0x85EBCA77u;
  h = (h << 13) | (h >> 19);
  h ^= static_cast<std::uint32_t>(y) * 0xC2B2AE3Du;
  h ^= h >> 16;
  h *= 0x7FEB352Du;
  h ^= h >> 15;
  h *= 0x846CA68Bu;
  h ^= h >> 16;
  return h;
}

// A direction across the ground, one for each grid point.
glm::vec2 gradient(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  float angle = static_cast<float>(hash(x, y, seed)) * (6.2831853f / 4294967296.0f);
  return {std::cos(angle), std::sin(angle)};
}

// Gradient noise (Perlin's), smooth hills about one unit apart, between about -0.7 and 0.7: its
// value in x, and how fast it rises along each axis in y and z.
glm::vec3 noise(glm::vec2 p, std::uint32_t seed) {
  glm::vec2 cell = glm::floor(p);
  glm::vec2 f = p - cell;
  auto ix = static_cast<std::int32_t>(cell.x), iy = static_cast<std::int32_t>(cell.y);
  glm::vec2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
  glm::vec2 du = 30.0f * f * f * (f * (f - 2.0f) + 1.0f);
  glm::vec2 ga = gradient(ix, iy, seed), gb = gradient(ix + 1, iy, seed);
  glm::vec2 gc = gradient(ix, iy + 1, seed), gd = gradient(ix + 1, iy + 1, seed);
  float va = glm::dot(ga, f), vb = glm::dot(gb, f - glm::vec2(1.0f, 0.0f));
  float vc = glm::dot(gc, f - glm::vec2(0.0f, 1.0f)), vd = glm::dot(gd, f - glm::vec2(1.0f, 1.0f));
  float k = va - vb - vc + vd;
  float value = va + u.x * (vb - va) + u.y * (vc - va) + u.x * u.y * k;
  glm::vec2 slope = ga + u.x * (gb - ga) + u.y * (gc - ga) + u.x * u.y * (ga - gb - gc + gd) +
                    du * (glm::vec2(u.y, u.x) * k + glm::vec2(vb - va, vc - va));
  return {value, slope.x, slope.y};
}

// Each octave is turned a little from the last, so their grids never line up.
glm::vec2 turn(glm::vec2 p) { return {0.8f * p.x - 0.6f * p.y, 0.6f * p.x + 0.8f * p.y}; }

// Octaves of noise, each twice as fine and half as tall as the last: rolling land, about -1 to 1.
float layered(glm::vec2 p, int octaves, std::uint32_t seed) {
  float sum = 0.0f, amplitude = 0.5f;
  for (int i = 0; i < octaves; ++i) {
    sum += amplitude * noise(p, seed + static_cast<std::uint32_t>(i)).x;
    amplitude *= 0.5f;
    p = turn(p) * 2.0f;
  }
  return sum * 2.0f;
}

// Octaves of noise where each finer one is damped wherever the coarser ones are already steep, so
// slopes run smooth and long and the fine detail gathers in valleys and on ridges, as if worn down
// by water (Íñigo Quílez's "eroded" terrain). About -1 to 1.
float eroded(glm::vec2 p, int octaves, std::uint32_t seed) {
  float sum = 0.0f, amplitude = 0.5f;
  glm::vec2 slope(0.0f);
  for (int i = 0; i < octaves; ++i) {
    glm::vec3 n = noise(p, seed + static_cast<std::uint32_t>(i));
    slope += glm::vec2(n.y, n.z);
    sum += amplitude * n.x / (1.0f + glm::dot(slope, slope));
    amplitude *= 0.5f;
    p = turn(p) * 2.0f;
  }
  return sum * 2.0f;
}

// Octaves of sharp crests: each the noise's zero line turned into a ridge, and each finer octave
// stronger where the coarser crests already stand, so ridges branch off ridges and the valleys
// between stay smooth (Musgrave's ridged multifractal). About 0 to 1.
float ridged(glm::vec2 p, int octaves, std::uint32_t seed) {
  float sum = 0.0f, amplitude = 0.5f, weight = 1.0f;
  for (int i = 0; i < octaves; ++i) {
    float ridge = 1.0f - std::min(std::abs(noise(p, seed + static_cast<std::uint32_t>(i)).x) * 1.5f, 1.0f);
    ridge *= ridge * weight;
    weight = std::clamp(ridge * 2.0f, 0.0f, 1.0f);
    sum += amplitude * ridge;
    amplitude *= 0.5f;
    p = turn(p) * 2.0f;
  }
  return sum;
}

// Seeds for each part of the formula, apart from each other.
constexpr std::uint32_t kWarp = 101, kRange = 211, kMountains = 307, kCrests = 353, kHills = 401, kSnowline = 503, kGreens = 601;

}  // namespace

float Terrain::height(float x, float z) const {
  glm::vec2 p(x, z);
  // The land is bent a little first, so nothing in it runs straight.
  glm::vec2 bend(layered(p / 4000.0f, 3, seed_ + kWarp), layered(p / 4000.0f + 17.3f, 3, seed_ + kWarp));
  p += bend * 500.0f;
  // Where the mountains stand: ranges a few kilometers across, with lowland between.
  float range = smoothstep(-0.2f, 0.5f, layered(p / 14000.0f, 3, seed_ + kRange));
  // Each range is a broad, worn massif with sharp crests on it, the crests tallest where the
  // massif is.
  float massif = std::max(eroded(p / 6000.0f, 8, seed_ + kMountains) * 0.5f + 0.5f, 0.0f);
  float crests = ridged(p / 2500.0f, 7, seed_ + kCrests);
  float mountains = range * (std::pow(massif, 1.5f) * 2400.0f + crests * massif * 1400.0f);
  float hills = layered(p / 1800.0f, 6, seed_ + kHills) * 70.0f;
  return 150.0f + hills + mountains;
}

glm::vec3 Terrain::color(float x, float z, float height, float up) const {
  glm::vec2 p(x, z);
  constexpr glm::vec3 kMeadow(0.085f, 0.125f, 0.04f);
  constexpr glm::vec3 kForest(0.035f, 0.06f, 0.025f);
  constexpr glm::vec3 kAlpine(0.12f, 0.11f, 0.06f);
  constexpr glm::vec3 kRock(0.16f, 0.15f, 0.13f);
  constexpr glm::vec3 kSnow(0.75f, 0.77f, 0.8f);
  // Lowland greens: patches of forest among meadows.
  float forest = smoothstep(-0.1f, 0.2f, layered(p / 900.0f, 4, seed_ + kGreens));
  glm::vec3 color = glm::mix(kMeadow, kForest, forest);
  // Above the trees, short brownish alpine grass.
  float treeline = 1500.0f + layered(p / 2000.0f, 3, seed_ + kSnowline) * 150.0f;
  color = glm::mix(color, kAlpine, smoothstep(treeline - 100.0f, treeline + 100.0f, height));
  // Bare rock where it's too steep for soil, and more of it high up.
  float steep = 1.0f - smoothstep(0.7f, 0.85f, up - smoothstep(2000.0f, 2800.0f, height) * 0.2f);
  color = glm::mix(color, kRock, steep);
  // Snow above the snowline, where the ground is level enough to hold it.
  float snowline = treeline + 450.0f;
  float snow = smoothstep(snowline - 60.0f, snowline + 60.0f, height) * smoothstep(0.6f, 0.75f, up);
  return glm::mix(color, kSnow, snow);
}

std::shared_ptr<const Patch> Patch::generate(const Terrain& terrain) {
  auto patch = std::make_shared<Patch>();
  patch->seed_ = terrain.seed();
  constexpr float kStep = kSize / static_cast<float>(kPoints - 1);
  constexpr float kCorner = -kSize * 0.5f;
  patch->heights_.resize(static_cast<std::size_t>(kPoints) * kPoints);
  auto mesh = std::make_shared<render::Mesh>();
  mesh->vertices.resize(patch->heights_.size());
  mesh->colors.resize(patch->heights_.size());

  // Rows go to every core in turn: first the heights, then everything that needs neighbors'.
  auto onEveryCore = [](auto work) {
    unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::jthread> threads;
    for (unsigned core = 0; core < cores; ++core) {
      threads.emplace_back([&, core] {
        for (std::uint32_t row = core; row < kPoints; row += cores) work(row);
      });
    }
  };
  onEveryCore([&](std::uint32_t row) {
    float z = kCorner + static_cast<float>(row) * kStep;
    for (std::uint32_t column = 0; column < kPoints; ++column) {
      float x = kCorner + static_cast<float>(column) * kStep;
      patch->heights_[row * kPoints + column] = terrain.height(x, z);
    }
  });
  auto at = [&](std::int64_t column, std::int64_t row) {
    column = std::clamp<std::int64_t>(column, 0, kPoints - 1);
    row = std::clamp<std::int64_t>(row, 0, kPoints - 1);
    return patch->heights_[static_cast<std::size_t>(row * kPoints + column)];
  };
  onEveryCore([&](std::uint32_t row) {
    float z = kCorner + static_cast<float>(row) * kStep;
    for (std::uint32_t column = 0; column < kPoints; ++column) {
      float x = kCorner + static_cast<float>(column) * kStep;
      float h = at(column, row);
      glm::vec3 normal = glm::normalize(
          glm::vec3(at(column - 1, row) - at(column + 1, row), 2.0f * kStep, at(column, row - 1) - at(column, row + 1)));
      std::size_t i = static_cast<std::size_t>(row) * kPoints + column;
      mesh->vertices[i] = {{x, h, z}, normal, {x, z}};
      glm::vec3 color = glm::clamp(terrain.color(x, z, h, normal.y) / kBrightest, 0.0f, 1.0f) * 255.0f + 0.5f;
      mesh->colors[i] = glm::u8vec4(glm::u8vec3(color), 255);
    }
  });

  mesh->indices.reserve(static_cast<std::size_t>(kPoints - 1) * (kPoints - 1) * 6);
  for (std::uint32_t row = 0; row + 1 < kPoints; ++row) {
    for (std::uint32_t column = 0; column + 1 < kPoints; ++column) {
      std::uint32_t a = row * kPoints + column, b = a + 1, c = a + kPoints, d = c + 1;
      // Counter-clockwise seen from above, with +z toward the viewer's bottom.
      mesh->indices.insert(mesh->indices.end(), {a, c, b, b, c, d});
    }
  }
  auto highest = std::max_element(patch->heights_.begin(), patch->heights_.end());
  auto index = static_cast<std::uint32_t>(highest - patch->heights_.begin());
  patch->summit_ = {kCorner + static_cast<float>(index % kPoints) * kStep, *highest,
                    kCorner + static_cast<float>(index / kPoints) * kStep};
  patch->mesh_ = std::move(mesh);
  return patch;
}

float Patch::heightAt(float x, float z) const {
  constexpr float kStep = kSize / static_cast<float>(kPoints - 1);
  float u = (x + kSize * 0.5f) / kStep, v = (z + kSize * 0.5f) / kStep;
  if (u < 0.0f || v < 0.0f || u > static_cast<float>(kPoints - 1) || v > static_cast<float>(kPoints - 1)) return 0.0f;
  auto column = std::min(static_cast<std::uint32_t>(u), kPoints - 2), row = std::min(static_cast<std::uint32_t>(v), kPoints - 2);
  float fu = u - static_cast<float>(column), fv = v - static_cast<float>(row);
  const float* line = &heights_[static_cast<std::size_t>(row) * kPoints + column];
  float near = glm::mix(line[0], line[1], fu), far = glm::mix(line[kPoints], line[kPoints + 1], fu);
  return glm::mix(near, far, fv);
}

}  // namespace archipelago::proclab
