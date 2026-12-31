#include "coast.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace archipelago::waterlab {
namespace {

float smoothstep(float edge0, float edge1, float x) {
  float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// How high the land stands behind every shore, and how deep the open sea gets.
constexpr float kInland = 3.0f;
constexpr float kOpenSea = -20.0f;
// The middle three shores are rock, this far along the coast either way; beyond is sand.
constexpr float kRockTo = 75.0f;

// Each shore's profile: its height at a distance `out` from the shoreline toward the open sea,
// negative inland.
float gentleSlope(float out) { return -out * 0.08f; }  // 1 in 12, like a beach
float rockSlab(float out) { return -out * 0.3f; }      // 17°, bare rock sliding under
float rockFace(float out) {                            // a 4 m wall dropping to 8 m deep
  float wall = glm::mix(4.0f, -8.0f, smoothstep(-1.2f, 1.2f, out));
  return wall + std::max(-out, 0.0f) * 0.02f - std::max(out - 10.0f, 0.0f) * 0.1f;
}
float shelf(float out) {  // a flat shelf 60 cm under, ending 18 m out in a drop to 8 m
  float onto = std::max(-out * 0.3f, -0.6f);
  return glm::mix(onto, -8.0f - std::max(out - 20.0f, 0.0f) * 0.1f, smoothstep(17.0f, 20.0f, out));
}
float boulderBed(float out) { return -out * 0.1f; }  // 1 in 10, with boulders strewn down it

float profile(std::size_t shore, float out) {
  switch (shore) {
    case 1: return rockSlab(out);
    case 2: return rockFace(out);
    case 3: return shelf(out);
    case 4: return boulderBed(out);
    default: return gentleSlope(out);
  }
}

// A small, repeatable random number generator, so the boulders lie the same way every run.
class Random {
 public:
  float next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return static_cast<float>(state_ & 0xFFFFFF) / static_cast<float>(0x1000000);
  }
  float between(float low, float high) { return low + (high - low) * next(); }

 private:
  std::uint32_t state_ = 0x9E3779B9u;
};

// The lines of the land's grid along one axis: every `step` meters over the middle, then each
// 25% further apart out to the horizon both ways.
std::vector<float> gridLines(float low, float high, float step) {
  std::vector<float> middle;
  for (float v = low; v <= high + 1e-3f; v += step) middle.push_back(v);
  std::vector<float> lines;
  for (float gap = step, v = low - gap; v > -1.0e7f; gap *= 1.25f, v -= gap) lines.push_back(v);
  std::reverse(lines.begin(), lines.end());
  lines.insert(lines.end(), middle.begin(), middle.end());
  for (float gap = step, v = high + gap; v < 1.0e7f; gap *= 1.25f, v += gap) lines.push_back(v);
  return lines;
}

// The across-coast lines: finer where the shores meet the water.
std::vector<float> acrossLines() {
  std::vector<float> lines = gridLines(-130.0f, 60.0f, 1.0f);
  std::vector<float> fine;
  for (float z : lines) {
    if (z >= -30.0f && z < 12.0f) {
      fine.push_back(z);
      fine.push_back(z + 0.5f);
    } else {
      fine.push_back(z);
    }
  }
  return fine;
}

// A boulder: a plain smooth oval, stretched to its radii.
void addBoulder(render::Mesh& mesh, glm::vec3 center, glm::vec3 radii) {
  constexpr int kRings = 12, kAround = 20;
  auto first = static_cast<std::uint32_t>(mesh.vertices.size());
  for (int ring = 0; ring <= kRings; ++ring) {
    float polar = std::numbers::pi_v<float> * static_cast<float>(ring) / kRings;
    for (int a = 0; a < kAround; ++a) {
      float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(a) / kAround;
      glm::vec3 direction(std::sin(polar) * std::cos(angle), std::cos(polar), std::sin(polar) * std::sin(angle));
      mesh.vertices.push_back({center + direction * radii, glm::normalize(direction / radii)});
    }
  }
  for (int ring = 0; ring < kRings; ++ring) {
    for (int a = 0; a < kAround; ++a) {
      auto at = [&](int r, int i) { return first + static_cast<std::uint32_t>(r * kAround + (i % kAround)); };
      mesh.indices.insert(mesh.indices.end(), {at(ring, a), at(ring, a + 1), at(ring + 1, a + 1), at(ring, a), at(ring + 1, a + 1), at(ring + 1, a)});
    }
  }
}

}  // namespace

Coast::Coast() {
  // The boulders: plain ovals strewn across the last shore, from the waterline out to about 1.5 m
  // deep, most of them showing above the water.
  Random random;
  float x0 = kShores[4].x;
  for (int i = 0; i < 26; ++i) {
    float across = random.between(-16.0f, 2.0f);
    glm::vec3 radii(random.between(0.5f, 1.8f), 0.0f, random.between(0.5f, 1.8f));
    radii.y = std::min(radii.x, radii.z) * random.between(0.6f, 0.9f);
    float bed = boulderBed(-across);
    glm::vec3 center(x0 + random.between(-20.0f, 20.0f), bed + radii.y * random.between(0.1f, 0.5f), across);
    stones_.push_back({center, radii});
  }

  // The land: a grid whose height comes from the shores, fine near them and growing to the horizon,
  // its triangles shared out between the sand and the rock by where they lie along the coast.
  auto land = std::make_shared<render::Mesh>();
  std::vector<float> along = gridLines(-170.0f, 170.0f, 2.0f);
  std::vector<float> across = acrossLines();
  for (float z : across) {
    for (float x : along) {
      float e = std::max(0.25f, std::abs(x) * 1e-3f);
      glm::vec3 normal = glm::normalize(glm::vec3(groundHeight(x - e, z) - groundHeight(x + e, z), 2.0f * e,
                                                  groundHeight(x, z - e) - groundHeight(x, z + e)));
      land->vertices.push_back({{x, groundHeight(x, z), z}, normal});
    }
  }
  auto width = static_cast<std::uint32_t>(along.size());
  for (std::uint32_t row = 0; row + 1 < across.size(); ++row) {
    for (std::uint32_t column = 0; column + 1 < width; ++column) {
      std::uint32_t a = row * width + column, b = a + 1, c = a + width, d = c + 1;
      land->indices.insert(land->indices.end(), {a, c, d, a, d, b});
    }
  }
  auto sand = std::make_shared<render::Mesh>(), rock = std::make_shared<render::Mesh>();
  sand->vertices = rock->vertices = land->vertices;
  // Two triangles to a square of the grid, kept together so the line between sand and rock is straight.
  for (std::size_t i = 0; i + 5 < land->indices.size(); i += 6) {
    float x = 0.5f * (land->vertices[land->indices[i]].position.x + land->vertices[land->indices[i + 2]].position.x);
    render::Mesh& part = std::abs(x) > kRockTo ? *sand : *rock;
    part.indices.insert(part.indices.end(), land->indices.begin() + static_cast<std::ptrdiff_t>(i), land->indices.begin() + static_cast<std::ptrdiff_t>(i) + 6);
  }
  sand_ = sand;
  rock_ = rock;

  auto boulders = std::make_shared<render::Mesh>();
  for (const Boulder& stone : stones_) addBoulder(*boulders, stone.center, stone.radii);
  boulders_ = boulders;

  // The depth the water reads: a square around the shores, 0.3125 m a sample, boulders included.
  auto map = std::make_shared<render::HeightMap>();
  map->corner = {-320.0f, -400.0f};
  map->size = 640.0f;
  map->resolution = 2049;
  map->heights.resize(std::size_t{map->resolution} * map->resolution);
  float spacing = map->size / static_cast<float>(map->resolution - 1);
  for (std::uint32_t row = 0; row < map->resolution; ++row) {
    for (std::uint32_t column = 0; column < map->resolution; ++column) {
      map->heights[std::size_t{row} * map->resolution + column] =
          height(map->corner.x + static_cast<float>(column) * spacing, map->corner.y + static_cast<float>(row) * spacing);
    }
  }
  heights_ = map;
}

float Coast::groundHeight(float x, float z) const {
  // Each shore's share at this point along the coast, blending over 12 m where two meet; past the
  // last shore at either end, the gentle slope runs on.
  float total = 0.0f, weights = 0.0f;
  for (std::size_t i = 0; i < kShores.size(); ++i) {
    float weight = 1.0f - smoothstep(19.0f, 31.0f, std::abs(x - kShores[i].x));
    if (i == 0) weight = std::max(weight, 1.0f - smoothstep(kShores[0].x - 31.0f, kShores[0].x - 19.0f, x));
    if (i == 0) weight = std::max(weight, smoothstep(kShores[4].x + 19.0f, kShores[4].x + 31.0f, x));
    total += weight * profile(i, -z);
    weights += weight;
  }
  float h = weights > 0.0f ? total / weights : gentleSlope(-z);
  // Far inland the land levels out, and far out the seabed does.
  h = glm::mix(std::min(h, kInland + 1.0f), kInland, smoothstep(30.0f, 60.0f, z));
  return glm::mix(std::max(h, kOpenSea), kOpenSea, smoothstep(-60.0f, -150.0f, z));
}

float Coast::height(float x, float z) const {
  float h = groundHeight(x, z);
  // The boulders all lie on the last shore.
  if (std::abs(x - kShores[4].x) > 24.0f || z > 5.0f || z < -20.0f) return h;
  for (const Boulder& stone : stones_) {
    glm::vec2 offset = (glm::vec2(x, z) - glm::vec2(stone.center.x, stone.center.z)) / glm::vec2(stone.radii.x, stone.radii.z);
    float inside = 1.0f - glm::dot(offset, offset);
    if (inside > 0.0f) h = std::max(h, stone.center.y + stone.radii.y * std::sqrt(inside));
  }
  return h;
}

}  // namespace archipelago::waterlab
