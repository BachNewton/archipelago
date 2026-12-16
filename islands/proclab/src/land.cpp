#include "land.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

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

// How much of an octave whose hills are `wave` apart shows in samples `cell` apart, both in the
// noise's units: all of it down to four samples a hill, none from two, as samples any sparser would
// land on its hills by chance. A cell of 0 shows every octave.
float shown(float wave, float cell) { return cell > 0.0f ? std::clamp((wave / cell - 2.0f) * 0.5f, 0.0f, 1.0f) : 1.0f; }

// Octaves of noise, each twice as fine and half as tall as the last: rolling land, about -1 to 1.
float layered(glm::vec2 p, int octaves, std::uint32_t seed, float cell = 0.0f) {
  float sum = 0.0f, amplitude = 0.5f, wave = 1.0f;
  for (int i = 0; i < octaves; ++i) {
    float share = shown(wave, cell);
    if (share <= 0.0f) break;
    sum += amplitude * share * noise(p, seed + static_cast<std::uint32_t>(i)).x;
    amplitude *= 0.5f;
    wave *= 0.5f;
    p = turn(p) * 2.0f;
  }
  return sum * 2.0f;
}

// Octaves of noise where each finer one is damped wherever the coarser ones are already steep, so
// slopes run smooth and long and the fine detail gathers in valleys and on ridges, as if worn down
// by water (Íñigo Quílez's "eroded" terrain). About -1 to 1.
float eroded(glm::vec2 p, int octaves, std::uint32_t seed, float cell = 0.0f) {
  float sum = 0.0f, amplitude = 0.5f, wave = 1.0f;
  glm::vec2 slope(0.0f);
  for (int i = 0; i < octaves; ++i) {
    float share = shown(wave, cell);
    if (share <= 0.0f) break;
    glm::vec3 n = noise(p, seed + static_cast<std::uint32_t>(i)) * share;
    slope += glm::vec2(n.y, n.z);
    sum += amplitude * n.x / (1.0f + glm::dot(slope, slope));
    amplitude *= 0.5f;
    wave *= 0.5f;
    p = turn(p) * 2.0f;
  }
  return sum * 2.0f;
}

// Octaves of sharp crests: each the noise's zero line turned into a ridge, and each finer octave
// stronger where the coarser crests already stand, so ridges branch off ridges and the valleys
// between stay smooth (Musgrave's ridged multifractal). About 0 to 1.
float ridged(glm::vec2 p, int octaves, std::uint32_t seed, float cell = 0.0f) {
  float sum = 0.0f, amplitude = 0.5f, weight = 1.0f, wave = 1.0f;
  for (int i = 0; i < octaves; ++i) {
    float share = shown(wave, cell);
    if (share <= 0.0f) break;
    float ridge = 1.0f - std::min(std::abs(noise(p, seed + static_cast<std::uint32_t>(i)).x) * 1.5f, 1.0f);
    ridge *= ridge * weight;
    weight = std::clamp(ridge * 2.0f, 0.0f, 1.0f);
    sum += amplitude * share * ridge;
    amplitude *= 0.5f;
    wave *= 0.5f;
    p = turn(p) * 2.0f;
  }
  return sum;
}

// Seeds for each part of the formula, apart from each other.
constexpr std::uint32_t kWarp = 101, kRange = 211, kMountains = 307, kCrests = 353, kHills = 401, kSnowline = 503, kGreens = 601;

}  // namespace

float Terrain::height(float x, float z, float cell) const {
  glm::vec2 p(x, z);
  if (!cutDetail_) cell = 0.0f;
  // The land is bent a little first, so nothing in it runs straight.
  glm::vec2 bend(layered(p / 4000.0f, 3, seed_ + kWarp, cell / 4000.0f), layered(p / 4000.0f + 17.3f, 3, seed_ + kWarp, cell / 4000.0f));
  p += bend * 500.0f;
  // Where the mountains stand: ranges ten to twenty kilometers across, with lowland between.
  float range = smoothstep(-0.2f, 0.5f, layered(p / 14000.0f, 3, seed_ + kRange, cell / 14000.0f));
  // Each range is a broad, worn massif with sharp crests on it, the crests tallest where the
  // massif is.
  float massif = std::max(eroded(p / 6000.0f, 8, seed_ + kMountains, cell / 6000.0f) * 0.5f + 0.5f, 0.0f);
  float crests = ridged(p / 2500.0f, 7, seed_ + kCrests, cell / 2500.0f);
  float mountains = range * (std::pow(massif, 1.5f) * 2400.0f + crests * massif * 1400.0f);
  float hills = layered(p / 1800.0f, 6, seed_ + kHills, cell / 1800.0f) * 70.0f;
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

namespace {

constexpr int kPoints = Tile::kCells + 1;

// The tile's edge points going round: along z = 0, along x = far, back along z = far and back along
// x = 0, each side's first point being the corner it starts from.
const std::array<std::uint32_t, 4 * Tile::kCells>& rimOf() {
  static const std::array<std::uint32_t, 4 * Tile::kCells> rim = [] {
    constexpr int kCells = Tile::kCells;
    std::array<std::uint32_t, 4 * kCells> points;
    for (int n = 0; n < kCells; ++n) {
      points[n] = static_cast<std::uint32_t>(n);
      points[kCells + n] = static_cast<std::uint32_t>(n * kPoints + kCells);
      points[2 * kCells + n] = static_cast<std::uint32_t>(kCells * kPoints + kCells - n);
      points[3 * kCells + n] = static_cast<std::uint32_t>((kCells - n) * kPoints);
    }
    return points;
  }();
  return rim;
}

// Hangs the skirt, the points after the grid's, below the edge points it hangs from, `depth`
// meters, in their colors or in `paint`.
void hang(render::Mesh& mesh, float depth, std::optional<glm::u8vec4> paint = std::nullopt) {
  const auto& rim = rimOf();
  std::size_t first = static_cast<std::size_t>(kPoints) * kPoints;
  for (std::size_t n = 0; n < rim.size(); ++n) {
    render::Mesh::Vertex hanging = mesh.vertices[rim[n]];
    hanging.position.y -= depth;
    mesh.vertices[first + n] = hanging;
    mesh.colors[first + n] = paint.value_or(mesh.colors[rim[n]]);
  }
}

// A stitched tile's skirt covers only the GPU's rounding cracks, so a quarter of a cell is plenty
// and never deep enough to show past a slope; an unstitched tile's covers the steps between tiles.
constexpr float kStitchedSkirt = 0.25f, kUnstitchedSkirt = 1.5f;

}  // namespace

float TileKey::size() const { return Tile::kFinestCell * static_cast<float>(Tile::kCells) * std::ldexp(1.0f, level); }

std::size_t TileKeyHash::operator()(const TileKey& key) const {
  std::uint64_t h = static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.x)) * 0x9E3779B97F4A7C15ull;
  h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.z)) * 0xC2B2AE3D27D4EB4Full + (h >> 29);
  h ^= static_cast<std::uint64_t>(key.level) * 0x165667B19E3779F9ull + (h >> 32);
  return static_cast<std::size_t>(h);
}

std::shared_ptr<const Tile> Tile::make(const Terrain& terrain, TileKey key) {
  // Heights with a ring of points beyond the tile, so normals at its edges come out as its
  // neighbors' do.
  constexpr int kRing = kPoints + 2;
  float size = key.size();
  float cell = size / static_cast<float>(kCells);
  glm::vec2 corner = key.corner();
  std::array<float, kRing * kRing> heights;
  for (int j = 0; j < kRing; ++j) {
    for (int i = 0; i < kRing; ++i) {
      heights[j * kRing + i] = terrain.height(corner.x + static_cast<float>(i - 1) * cell, corner.y + static_cast<float>(j - 1) * cell, cell);
    }
  }
  auto at = [&](int i, int j) { return heights[(j + 1) * kRing + (i + 1)]; };

  auto tile = std::make_shared<Tile>();
  tile->key = key;
  tile->lowest = std::numeric_limits<float>::max();
  tile->highest = std::numeric_limits<float>::lowest();
  auto mesh = std::make_shared<render::Mesh>();
  mesh->vertices.reserve(kPoints * kPoints + 4 * kCells);
  mesh->colors.reserve(mesh->vertices.capacity());
  for (int j = 0; j < kPoints; ++j) {
    for (int i = 0; i < kPoints; ++i) {
      float h = at(i, j);
      tile->lowest = std::min(tile->lowest, h);
      tile->highest = std::max(tile->highest, h);
      glm::vec3 normal = glm::normalize(glm::vec3(at(i - 1, j) - at(i + 1, j), 2.0f * cell, at(i, j - 1) - at(i, j + 1)));
      glm::vec2 local(static_cast<float>(i) * cell, static_cast<float>(j) * cell);
      mesh->vertices.push_back({{local.x, h, local.y}, normal, corner + local});
      glm::vec3 color = glm::clamp(terrain.color(corner.x + local.x, corner.y + local.y, h, normal.y) / kBrightest, 0.0f, 1.0f);
      mesh->colors.push_back(glm::u8vec4(glm::u8vec3(color * 255.0f + 0.5f), 255));
    }
  }
  mesh->indices.reserve(kCells * kCells * 6 + 4 * kCells * 12);
  for (int j = 0; j < kCells; ++j) {
    for (int i = 0; i < kCells; ++i) {
      auto a = static_cast<std::uint32_t>(j * kPoints + i), b = a + 1, c = a + kPoints, d = c + 1;
      // Counter-clockwise seen from above.
      mesh->indices.insert(mesh->indices.end(), {a, c, b, b, c, d});
    }
  }

  // A skirt hangs from every edge, so no hairline crack shows where tiles meet: their edges are
  // stitched to meet exactly (drawn), but the GPU places two tiles' points by sums that can
  // round apart. Its sides face both ways, since a crack can be seen from either.
  const std::array<std::uint32_t, 4 * kCells>& rim = rimOf();
  auto first = static_cast<std::uint32_t>(mesh->vertices.size());
  mesh->vertices.resize(first + rim.size());
  mesh->colors.resize(first + rim.size());
  hang(*mesh, cell * kStitchedSkirt);
  for (std::uint32_t n = 0; n < rim.size(); ++n) {
    std::uint32_t next = (n + 1) % rim.size();
    std::uint32_t a = rim[n], b = rim[next], c = first + n, d = first + next;
    mesh->indices.insert(mesh->indices.end(), {a, b, c, b, d, c, a, c, b, b, c, d});
  }
  tile->mesh = std::move(mesh);
  return tile;
}

std::shared_ptr<const render::Mesh> Tile::drawn(const std::array<const Tile*, 4>& coarser, Seams seams) const {
  auto stitched = std::make_shared<render::Mesh>(*mesh);
  float cell = key.size() / static_cast<float>(kCells);
  glm::vec2 corner = key.corner();
  for (int side = 0; side < 4 && seams.stitch; ++side) {
    const Tile* beside = coarser[static_cast<std::size_t>(side)];
    if (!beside) continue;
    const render::Mesh& other = *beside->mesh;
    float otherCell = beside->key.size() / static_cast<float>(kCells);
    glm::vec2 otherCorner = beside->key.corner();
    for (int n = 0; n <= kCells; ++n) {
      glm::ivec2 at = side == 0 ? glm::ivec2(n, 0) : side == 1 ? glm::ivec2(kCells, n) : side == 2 ? glm::ivec2(n, kCells) : glm::ivec2(0, n);
      // Where this point falls on the coarser tile's grid, which runs along its edge here.
      glm::vec2 there = (corner + glm::vec2(at) * cell - otherCorner) / otherCell;
      glm::ivec2 low = glm::clamp(glm::ivec2(glm::floor(there)), glm::ivec2(0), glm::ivec2(kCells - 1));
      glm::vec2 f = glm::clamp(there - glm::vec2(low), 0.0f, 1.0f);
      auto index = [&](int i, int j) { return static_cast<std::size_t>((low.y + j) * kPoints + low.x + i); };
      float weights[4] = {(1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y};
      std::size_t corners[4] = {index(0, 0), index(1, 0), index(0, 1), index(1, 1)};
      float height = 0.0f;
      glm::vec3 normal(0.0f), color(0.0f);
      for (int k = 0; k < 4; ++k) {
        height += other.vertices[corners[k]].position.y * weights[k];
        normal += other.vertices[corners[k]].normal * weights[k];
        color += glm::vec3(other.colors[corners[k]]) * weights[k];
      }
      std::size_t mine = static_cast<std::size_t>(at.y * kPoints + at.x);
      stitched->vertices[mine].position.y = height;
      stitched->vertices[mine].normal = glm::normalize(normal);
      stitched->colors[mine] = glm::u8vec4(glm::u8vec3(color + 0.5f), 255);
    }
  }
  hang(*stitched, cell * (seams.stitch ? kStitchedSkirt : kUnstitchedSkirt),
       seams.showSkirts ? std::optional(glm::u8vec4(255, 0, 255, 255)) : std::nullopt);
  return stitched;
}

}  // namespace archipelago::proclab
