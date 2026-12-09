#include "shore.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <cstring>
#include <map>
#include <thread>
#include <tuple>

namespace archipelago::skerry {
namespace {

// The ground is a grid of this many meters each way, this many meters between points.
constexpr float kExtent = 220.0f;
constexpr float kSpacing = 0.35f;
// The overlay's pixels along each side.
constexpr std::uint32_t kOverlayPixels = 2048;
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

// Smooth noise from about -1 to 1, about one bump per unit: gradient noise, a random slope at each
// point of a square grid, blended between them. Unlike blending random values, it shows no hint of
// the grid when cut off sharply into patches.
float noise(float x, float y, std::uint32_t seed) {
  float fx = std::floor(x), fy = std::floor(y);
  auto ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy);
  float tx = x - fx, ty = y - fy;
  auto slope = [seed](std::int32_t i, std::int32_t j, float dx, float dy) {
    float angle = random(i, j, seed) * 6.2831853f;
    return std::cos(angle) * dx + std::sin(angle) * dy;
  };
  float a = slope(ix, iy, tx, ty), b = slope(ix + 1, iy, tx - 1.0f, ty);
  float c = slope(ix, iy + 1, tx, ty - 1.0f), d = slope(ix + 1, iy + 1, tx - 1.0f, ty - 1.0f);
  float sx = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
  float sy = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
  return (a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy) * 1.6f;
}

// Noise in layers, each half the size and half the height of the one before, and each turned a
// different way, so no layer's grid lines up with another's.
float layered(float x, float y, int layers, std::uint32_t seed) {
  float total = 0.0f, amplitude = 1.0f;
  for (int i = 0; i < layers; ++i) {
    total += noise(x, y, seed + static_cast<std::uint32_t>(i)) * amplitude;
    float turnedX = x * 0.8f - y * 0.6f, turnedY = x * 0.6f + y * 0.8f;
    x = turnedX * 2.03f + 17.31f;
    y = turnedY * 2.03f - 9.17f;
    amplitude *= 0.5f;
  }
  return total;
}

float smoothstep(float edge0, float edge1, float x) {
  float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// The rock's colors, multiplying its greyed picture: pink-orange where the sea keeps it fresh,
// lichen grey to near black above it, paler lichen in patches, and the green-brown of algae.
const glm::vec3 kFreshRock{0.95f, 0.74f, 0.68f};
const glm::vec3 kLichen{0.3f, 0.31f, 0.3f};
const glm::vec3 kPaleLichen{0.68f, 0.69f, 0.66f};
const glm::vec3 kAlgae{0.42f, 0.44f, 0.27f};

glm::u8vec4 toColor(glm::vec3 color) {
  glm::vec3 c = glm::clamp(color, 0.0f, 1.0f) * 255.0f + 0.5f;
  return {static_cast<std::uint8_t>(c.r), static_cast<std::uint8_t>(c.g), static_cast<std::uint8_t>(c.b), 255};
}

// The color of rock at a point, from how high it stands above the sea, how flat it lies, and how
// deep into a crack it is. Fresh pink granite and lichen-grey lie side by side in big patches,
// the lichen more likely higher up and on flat tops; near-black lichen spots and pale crusts
// speckle it; it's darker where the splash keeps it wet, green-brown with algae under the water,
// and dark with soil and moss down its cracks.
glm::vec3 rockColor(float x, float z, float above, float flatness, float inCrack) {
  float patch = layered(x * 0.045f, z * 0.045f, 4, 301);
  float lichen = std::clamp(patch * 1.5f + 0.6f * smoothstep(0.0f, 1.5f, above) + 0.3f * smoothstep(0.85f, 0.97f, flatness) - 0.05f, 0.0f, 1.0f);
  lichen *= smoothstep(0.05f, 0.4f, above);
  float pale = smoothstep(0.1f, 0.6f, layered(x * 0.21f, z * 0.21f, 3, 303));
  float spots = smoothstep(0.45f, 0.85f, layered(x * 0.7f, z * 0.7f, 3, 304)) * smoothstep(0.2f, 0.8f, above);
  glm::vec3 color = glm::mix(kFreshRock, glm::mix(kLichen, kPaleLichen, pale * 0.7f), lichen);
  color *= 1.0f - 0.4f * spots;
  // Darker just above the water, where the splash keeps it wet, and under it, green-brown with
  // algae, darker deeper.
  color *= 1.0f - 0.35f * smoothstep(0.45f, 0.0f, above) * smoothstep(-0.1f, 0.0f, above);
  float under = smoothstep(-0.05f, -0.7f, above);
  color = glm::mix(color, kAlgae * (1.0f - 0.4f * smoothstep(-0.7f, -4.0f, above)), under);
  return glm::mix(color, glm::vec3(0.16f, 0.17f, 0.11f), inCrack);
}

// How much of the overlay's detail shows at a point, fading to nothing over its region's last few
// meters, where the rock's own colors take over.
float overlayShare(float x, float z) {
  glm::vec2 inside = glm::vec2(x, z) - Shore::kOverlayCorner;
  float toEdge = std::min(std::min(inside.x, inside.y), std::min(Shore::kOverlaySize - inside.x, Shore::kOverlaySize - inside.y));
  return smoothstep(1.0f, 8.0f, toEdge);
}

// A grid of points over a square, turned into triangles, each point colored by `color` from where
// it is, its height and its normal. `keep` decides, per triangle from the middle of its corners,
// whether it belongs to this mesh.
std::shared_ptr<const render::Mesh> grid(glm::vec2 center, float extent, float spacing, const std::function<float(float, float)>& height,
                                         const std::function<bool(float, float)>& keep,
                                         const std::function<glm::vec3(float, float, float, glm::vec3)>& color) {
  auto mesh = std::make_shared<render::Mesh>();
  int count = static_cast<int>(extent / spacing) + 1;
  float start = -extent * 0.5f;
  mesh->vertices.reserve(static_cast<std::size_t>(count) * static_cast<std::size_t>(count));
  mesh->colors.reserve(mesh->vertices.capacity());
  for (int j = 0; j < count; ++j) {
    for (int i = 0; i < count; ++i) {
      float x = center.x + start + static_cast<float>(i) * spacing;
      float z = center.y + start + static_cast<float>(j) * spacing;
      float h = height(x, z);
      float e = spacing * 0.5f;
      glm::vec3 normal = glm::normalize(glm::vec3(height(x - e, z) - height(x + e, z), 2.0f * e, height(x, z - e) - height(x, z + e)));
      mesh->vertices.push_back({{x, h, z}, normal, {x, z}});
      mesh->colors.push_back(toColor(color(x, z, h, normal)));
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

// Where the sea meets the rock along the shore, as a distance in z: it wanders, and bends inland
// into the cove around x = -6.
float waterline(float x) {
  float cove = (x + 6.0f) / 11.0f;
  return std::sin(x * 0.045f) * 4.0f + layered(x * 0.02f, 3.7f, 3, 11) * 6.0f + 10.0f * std::exp(-cove * cove);
}

// A boulder: a block with rounded corners, chipped by a few flat cuts across it, its surface a little
// uneven, stretched by `radii`, tilted and turned, and colored as rock by where each point ends up.
// Points the block's faces share are one point, so its shading carries smoothly across them.
void addBoulder(render::Mesh& mesh, glm::vec3 center, glm::vec3 radii, glm::vec3 turn, std::uint32_t seed) {
  constexpr int kSide = 10;
  const glm::vec3 axes[6][3] = {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
                                {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},  {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}}};
  // How square it is, and the cuts that chipped it.
  float squareness = 2.2f + 2.0f * random(static_cast<std::int32_t>(seed), 1, 801);
  struct Cut {
    glm::vec3 normal;
    float distance;
  };
  std::vector<Cut> cuts;
  int cutCount = 2 + static_cast<int>(random(static_cast<std::int32_t>(seed), 2, 801) * 4.0f);
  for (int k = 0; k < cutCount; ++k) {
    glm::vec3 n(random(static_cast<std::int32_t>(seed), 10 + k, 802) * 2.0f - 1.0f, random(static_cast<std::int32_t>(seed), 10 + k, 803) * 1.4f - 0.4f,
                random(static_cast<std::int32_t>(seed), 10 + k, 804) * 2.0f - 1.0f);
    cuts.push_back({glm::normalize(n), 0.62f + 0.3f * random(static_cast<std::int32_t>(seed), 10 + k, 805)});
  }
  glm::mat3 rotation = glm::mat3(glm::rotate(glm::mat4(1.0f), turn.y, glm::vec3(0, 1, 0)) * glm::rotate(glm::mat4(1.0f), turn.x, glm::vec3(1, 0, 0)) *
                                 glm::rotate(glm::mat4(1.0f), turn.z, glm::vec3(0, 0, 1)));

  // The block's points, each direction from its middle once.
  std::map<std::tuple<int, int, int>, std::uint32_t> shared;
  std::vector<glm::vec3> points;
  std::vector<std::uint32_t> indices;
  auto pointAt = [&](glm::vec3 d) {
    auto key = std::make_tuple(static_cast<int>(std::lround(d.x * 1000.0f)), static_cast<int>(std::lround(d.y * 1000.0f)),
                               static_cast<int>(std::lround(d.z * 1000.0f)));
    auto found = shared.find(key);
    if (found != shared.end()) return found->second;
    glm::vec3 u = glm::normalize(d);
    // The rounded block: the farthest a superellipsoid reaches this way, then cut back by each cut.
    float reach = std::pow(std::pow(std::abs(u.x), squareness) + std::pow(std::abs(u.y), squareness) + std::pow(std::abs(u.z), squareness),
                           -1.0f / squareness);
    for (const Cut& cut : cuts) {
      float toward = glm::dot(u, cut.normal);
      if (toward > 1e-3f) reach = std::min(reach, cut.distance / toward);
    }
    reach *= 1.0f + 0.05f * noise(u.x * 2.3f + u.y * 1.1f, u.z * 2.3f - u.y * 0.7f, seed) +
             0.02f * noise(u.x * 6.1f - u.y, u.z * 5.9f + u.y * 1.7f, seed + 1);
    glm::vec3 p = center + rotation * (u * reach * radii);
    auto index = static_cast<std::uint32_t>(points.size());
    points.push_back(p);
    shared.emplace(key, index);
    return index;
  };
  for (const auto& face : axes) {
    std::vector<std::uint32_t> faceIndices;
    for (int j = 0; j <= kSide; ++j) {
      for (int i = 0; i <= kSide; ++i) {
        glm::vec2 f = glm::vec2(i, j) / static_cast<float>(kSide) * 2.0f - 1.0f;
        faceIndices.push_back(pointAt(face[0] + face[1] * f.x + face[2] * f.y));
      }
    }
    for (int j = 0; j < kSide; ++j) {
      for (int i = 0; i < kSide; ++i) {
        std::uint32_t a = faceIndices[static_cast<std::size_t>(j * (kSide + 1) + i)], b = faceIndices[static_cast<std::size_t>(j * (kSide + 1) + i + 1)];
        std::uint32_t d = faceIndices[static_cast<std::size_t>((j + 1) * (kSide + 1) + i)], e = faceIndices[static_cast<std::size_t>((j + 1) * (kSide + 1) + i + 1)];
        indices.insert(indices.end(), {a, b, e, a, e, d});
      }
    }
  }
  std::vector<glm::vec3> normals(points.size(), glm::vec3(0.0f));
  for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
    glm::vec3 n = glm::cross(points[indices[t + 1]] - points[indices[t]], points[indices[t + 2]] - points[indices[t]]);
    for (int k = 0; k < 3; ++k) normals[indices[t + static_cast<std::size_t>(k)]] += n;
  }
  auto base = static_cast<std::uint32_t>(mesh.vertices.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    glm::vec3 p = points[i];
    glm::vec3 n = glm::normalize(normals[i]);
    mesh.vertices.push_back({p, n, {p.x + p.y * 0.7f, p.z + p.y * 0.4f}});
    mesh.colors.push_back(toColor(rockColor(p.x, p.z, p.y, n.y, 0.0f)));
  }
  for (std::uint32_t index : indices) mesh.indices.push_back(base + index);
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

  // The rock's own colors, giving way to the overlay's around the cove.
  auto colorRock = [](float x, float z, float h, glm::vec3 normal) {
    return glm::mix(rockColor(x, z, h, normal.y, 0.0f), glm::vec3(1.0f), overlayShare(x, z));
  };
  rock_ = grid({0.0f, 0.0f}, kExtent, kSpacing, [this](float x, float z) { return rockHeight(x, z); },
               [](float, float) { return true; }, colorRock);
  // The overlay: each pixel's height and flatness from the rock's points around it, its cracks and
  // colors worked out on every thread.
  {
    const render::Mesh& mesh = *rock_;
    int count = static_cast<int>(kExtent / kSpacing) + 1;
    auto sample = [&](float x, float z, float& h, float& flatness) {
      float fx = (x + kExtent * 0.5f) / kSpacing, fz = (z + kExtent * 0.5f) / kSpacing;
      int i = std::clamp(static_cast<int>(fx), 0, count - 2), j = std::clamp(static_cast<int>(fz), 0, count - 2);
      float tx = std::clamp(fx - static_cast<float>(i), 0.0f, 1.0f), tz = std::clamp(fz - static_cast<float>(j), 0.0f, 1.0f);
      auto at = [&](int a, int b) { return mesh.vertices[static_cast<std::size_t>(b * count + a)]; };
      auto mix = [&](auto get) {
        return (get(at(i, j)) * (1.0f - tx) + get(at(i + 1, j)) * tx) * (1.0f - tz) + (get(at(i, j + 1)) * (1.0f - tx) + get(at(i + 1, j + 1)) * tx) * tz;
      };
      h = mix([](const render::Mesh::Vertex& v) { return v.position.y; });
      flatness = mix([](const render::Mesh::Vertex& v) { return v.normal.y; });
    };
    auto overlay = std::make_shared<render::Texture>();
    overlay->width = overlay->height = kOverlayPixels;
    overlay->color = false;
    overlay->rgba.resize(std::size_t{kOverlayPixels} * kOverlayPixels * 4);
    auto rows = [&](std::uint32_t first, std::uint32_t step) {
      for (std::uint32_t row = first; row < kOverlayPixels; row += step) {
        for (std::uint32_t column = 0; column < kOverlayPixels; ++column) {
          float x = kOverlayCorner.x + (static_cast<float>(column) + 0.5f) * kOverlaySize / kOverlayPixels;
          float z = kOverlayCorner.y + (static_cast<float>(row) + 0.5f) * kOverlaySize / kOverlayPixels;
          float h, flatness;
          sample(x, z, h, flatness);
          float inCrack = crack(x, z);
          float share = overlayShare(x, z);
          glm::vec3 color = glm::mix(glm::vec3(1.0f), rockColor(x, z, h, flatness, inCrack), share);
          glm::u8vec4 texel = toColor(color);
          texel.a = static_cast<std::uint8_t>((1.0f - inCrack * share) * 255.0f + 0.5f);
          std::memcpy(&overlay->rgba[(std::size_t{row} * kOverlayPixels + column) * 4], &texel, 4);
        }
      }
    };
    unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < threads; ++t) workers.emplace_back(rows, t, threads);
    for (std::thread& worker : workers) worker.join();
    overlay_ = overlay;
  }

  gravel_ = grid({0.0f, 0.0f}, kExtent, kSpacing, [this](float x, float z) { return gravelHeight(x, z); },
                 [this](float x, float z) { return graveliness(x, z) > 0.01f; },
                 [](float x, float z, float h, glm::vec3) {
                   // Gravel, a little patchy, wet and dark at the waterline, algae-covered under it.
                   glm::vec3 color(0.95f + 0.1f * layered(x * 0.3f, z * 0.3f, 2, 401));
                   color *= 1.0f - 0.35f * smoothstep(0.35f, 0.0f, h);
                   return glm::mix(color, kAlgae * 1.3f, smoothstep(-0.1f, -0.8f, h));
                 });

  // Boulders along the waterline and out into the shallows, in loose clusters, thickest in the
  // cove: mostly knee-high or smaller, a few big ones, partly sunk into the ground and tilted.
  auto boulders = std::make_shared<render::Mesh>();
  std::uint32_t placed = 0;
  for (int j = 0; j < 160; ++j) {
    for (int i = 0; i < 160; ++i) {
      float x = (static_cast<float>(i) + random(i, j, 501)) * 1.1f - 88.0f;
      float z = (static_cast<float>(j) + random(i, j, 502)) * 1.1f - 88.0f;
      float ground = height(x, z);
      if (ground < -1.4f || ground > 0.6f) continue;
      float cluster = smoothstep(-0.2f, 0.6f, layered(x * 0.09f, z * 0.09f, 2, 508));
      float density = (0.05f + 0.25f * graveliness(x, z)) * (0.25f + 1.5f * cluster);
      if (random(i, j, 503) > density) continue;
      float size = 0.18f + std::pow(random(i, j, 504), 2.6f) * 1.5f;
      glm::vec3 radii(size * (0.75f + 0.5f * random(i, j, 505)), size * (0.45f + 0.35f * random(i, j, 506)), size * (0.8f + 0.3f * random(i, j, 509)));
      glm::vec3 center(x, ground + radii.y * (0.1f + 0.35f * random(i, j, 510)), z);
      glm::vec3 turn((random(i, j, 511) - 0.5f) * 0.6f, random(i, j, 507) * 6.2832f, (random(i, j, 512) - 0.5f) * 0.6f);
      boulderList_.push_back({center, radii});
      addBoulder(*boulders, center, radii, turn, 600 + placed++);
    }
  }
  boulders_ = boulders;

  // The ground's heights for the water, the boulders included, so waves and foam meet them too.
  auto heights = std::make_shared<render::HeightMap>();
  heights->corner = glm::vec2(-kExtent * 0.5f);
  heights->size = kExtent;
  heights->resolution = static_cast<std::uint32_t>(kExtent / kSpacing) + 1;
  heights->heights.reserve(std::size_t{heights->resolution} * heights->resolution);
  for (std::uint32_t j = 0; j < heights->resolution; ++j) {
    for (std::uint32_t i = 0; i < heights->resolution; ++i) {
      heights->heights.push_back(height(heights->corner.x + static_cast<float>(i) * kSpacing, heights->corner.y + static_cast<float>(j) * kSpacing));
    }
  }
  heights_ = heights;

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
                            [&islandHeight](float x, float z) { return islandHeight(x, z) > -3.0f; },
                            [](float x, float z, float h, glm::vec3 normal) { return rockColor(x, z, h, normal.y, 0.0f); }));
  }
}

// Where a point lies among the long joints, the few cracks that run far across the rock: a
// position across them, in joints, that wanders a meter or several along their length.
float jointPosition(float x, float z) {
  const glm::vec2 way = glm::normalize(kIceFlow + glm::vec2(-kIceFlow.y, kIceFlow.x) * 0.6f);
  return (glm::dot(glm::vec2(x, z), way) + layered(x * 0.015f, z * 0.015f, 3, 701) * 5.0f) / 16.0f;
}

float Shore::crack(float x, float z) const {
  glm::vec2 p(x, z);
  float deepest = 0.0f;

  // The network: the granite broken into irregular cells several meters across, stretched a little
  // the way the ice moved, their borders wobbling. Cracks run along the borders between cells,
  // each border its own width and strength, and half of them missing, so neighboring cells join
  // into larger, uneven slabs.
  const glm::vec2 across(-kIceFlow.y, kIceFlow.x);
  glm::vec2 warp(layered(x * 0.12f, z * 0.12f, 2, 711), layered(x * 0.12f + 31.0f, z * 0.12f - 17.0f, 2, 712));
  glm::vec2 q = glm::vec2(glm::dot(p, kIceFlow) / 1.4f, glm::dot(p, across)) / 8.0f + warp * 0.12f;
  glm::vec2 cell = glm::floor(q);
  float nearest = 1e9f, second = 1e9f;
  glm::ivec2 nearestId(0), secondId(0);
  for (int j = -1; j <= 1; ++j) {
    for (int i = -1; i <= 1; ++i) {
      glm::ivec2 id = glm::ivec2(cell) + glm::ivec2(i, j);
      glm::vec2 point = glm::vec2(id) + glm::vec2(random(id.x, id.y, 721), random(id.x, id.y, 722)) * 0.9f + 0.05f;
      float d = glm::length(q - point);
      if (d < nearest) {
        second = nearest;
        secondId = nearestId;
        nearest = d;
        nearestId = id;
      } else if (d < second) {
        second = d;
        secondId = id;
      }
    }
  }
  // How far from the border between the two nearest cells, in meters, roughly.
  float border = (second - nearest) * 0.5f * 8.0f;
  glm::ivec2 low = glm::min(nearestId, secondId), high = glm::max(nearestId, secondId);
  auto edge = static_cast<std::int32_t>(low.x * 7919 + low.y * 104729 + high.x * 1299709 + high.y * 15485863);
  if (random(edge, 3, 723) > 0.5f) {
    float width = 0.025f + 0.07f * random(edge, 4, 723);
    float strength = 0.4f + 0.6f * random(edge, 5, 723);
    deepest = (1.0f - smoothstep(width * 0.3f, width, border)) * strength;
  }

  // The long joints: a few cracks running far across the rock, wandering, breaking off and
  // starting again; the slabs step down across them.
  float u = jointPosition(x, z);
  float line = std::floor(u + 0.5f);
  auto index = static_cast<std::int32_t>(line);
  float distance = std::abs(u - line) * 16.0f;
  const glm::vec2 way = glm::normalize(kIceFlow + across * 0.6f);
  float along = glm::dot(p, glm::vec2(-way.y, way.x));
  float present = smoothstep(-0.2f, 0.25f, noise(along * 0.05f, line * 3.1f, 705));
  float width = 0.05f + 0.08f * random(index, 0, 704);
  deepest = std::max(deepest, (1.0f - smoothstep(width * 0.3f, width, distance)) * present);
  return deepest;
}

float Shore::graveliness(float x, float z) const {
  // The cove's gravel: across the bay, and from under the water up to where the rock rises behind.
  float across = (x + 6.0f) / 10.0f;
  float inland = z - waterline(x);
  float up = 1.0f - smoothstep(3.0f, 8.0f, inland + layered(x * 0.15f, 0.0f, 2, 91) * 1.5f);
  return std::exp(-across * across * across * across) * up;
}

float Shore::height(float x, float z) const {
  float rock = rockHeight(x, z);
  float ground = graveliness(x, z) > 0.01f ? std::max(rock, gravelHeight(x, z)) : rock;
  for (const Boulder& boulder : boulderList_) {
    glm::vec2 d = (glm::vec2(x, z) - glm::vec2(boulder.center.x, boulder.center.z)) / glm::vec2(boulder.radii.x, boulder.radii.z);
    float r2 = glm::dot(d, d);
    // Only boulders that break the surface count; one under it leaves the water's depth to the
    // ground beneath, so the water over it doesn't change color around it.
    float top = boulder.center.y + boulder.radii.y * std::sqrt(std::max(1.0f - r2, 0.0f));
    if (r2 < 1.0f && boulder.center.y + boulder.radii.y > 0.05f) ground = std::max(ground, top);
  }
  return ground;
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
  // The slabs between the long joints stand a little higher or lower than their neighbors, so the
  // rock steps down across them.
  float u = jointPosition(x, z);
  float line = std::floor(u + 0.5f);
  auto slab = [](float index) { return (random(static_cast<std::int32_t>(index), 1, 703) - 0.5f) * 0.9f; };
  float step = slab(line - 1.0f) + (slab(line) - slab(line - 1.0f)) * smoothstep(-0.1f, 0.1f, (u - line) * 16.0f);
  // The cove: a trough in the rock between its arms, deepest at the waterline, where the gravel
  // has gathered.
  float coveSide = (x + 6.0f) / 6.0f;
  float trough = std::exp(-coveSide * coveSide) * (1.0f - smoothstep(2.0f, 12.0f, inland));
  return std::max(ground, rock) + step - trough * 1.3f;
}

float Shore::gravelHeight(float x, float z) const {
  // Gravel and cobbles filling the cove's trough: a gentle slope from under the water up toward the
  // rock behind, showing only where it lies above the rock, so its edges follow the rock's arms.
  float inland = z - waterline(x);
  float beach = inland * (inland > 0.0f ? 0.1f : 0.16f) + layered(x * 0.4f, z * 0.4f, 2, 57) * 0.04f - 0.15f;
  return std::max(beach, -8.0f) - (1.0f - graveliness(x, z)) * 2.0f;
}

}  // namespace archipelago::skerry
