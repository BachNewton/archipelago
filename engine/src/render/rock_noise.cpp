#include "render/rock_noise.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <thread>

namespace archipelago::render {
namespace {

// A random slope at each whole-numbered point, repeating every period, as the shader's noise did.
glm::vec3 slopeAt(glm::ivec3 cell) {
  constexpr int period = static_cast<int>(kRockNoisePeriod);
  cell = ((cell % period) + period) % period;
  std::uint32_t h = static_cast<std::uint32_t>(cell.x) * 73856093u ^ static_cast<std::uint32_t>(cell.y) * 19349663u ^
                    static_cast<std::uint32_t>(cell.z) * 83492791u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return glm::vec3(static_cast<float>(h & 1023u), static_cast<float>((h >> 10) & 1023u), static_cast<float>((h >> 20) & 1023u)) /
             511.5f -
         1.0f;
}

// The noise's height and slope at a point, worked out together.
glm::vec4 noiseAndSlope(glm::vec3 p) {
  glm::ivec3 cell(glm::floor(p));
  glm::vec3 f = p - glm::floor(p);
  glm::vec3 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
  glm::vec3 du = 30.0f * f * f * (f * (f - 2.0f) + 1.0f);

  glm::vec3 g[8];
  float n[8];
  for (int i = 0; i < 8; ++i) {
    glm::ivec3 corner(i & 1, (i >> 1) & 1, (i >> 2) & 1);
    g[i] = slopeAt(cell + corner);
    n[i] = glm::dot(g[i], f - glm::vec3(corner));
  }
  // Corners by index: bit 0 is x, bit 1 is y, bit 2 is z.
  float k0 = n[0];
  float k1 = n[1] - n[0];
  float k2 = n[2] - n[0];
  float k3 = n[4] - n[0];
  float k4 = n[0] - n[1] - n[2] + n[3];
  float k5 = n[0] - n[2] - n[4] + n[6];
  float k6 = n[0] - n[1] - n[4] + n[5];
  float k7 = -n[0] + n[1] + n[2] - n[3] + n[4] - n[5] - n[6] + n[7];
  float height = k0 + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z;

  glm::vec3 blended = glm::mix(glm::mix(glm::mix(g[0], g[1], u.x), glm::mix(g[2], g[3], u.x), u.y),
                               glm::mix(glm::mix(g[4], g[5], u.x), glm::mix(g[6], g[7], u.x), u.y), u.z);
  glm::vec3 slope = blended + du * glm::vec3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
                                             k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                                             k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y);
  return glm::vec4(slope, height) * 1.6f;
}

// Fills a cube of texels with `pattern`, slices of it in parallel: it's a few million points.
template <class Pattern>
std::vector<glm::vec4> fill(Pattern pattern) {
  constexpr std::uint32_t n = kRockNoiseSize;
  std::vector<glm::vec4> texels(static_cast<std::size_t>(n) * n * n);
  float cellsPerTexel = static_cast<float>(kRockNoisePeriod) / static_cast<float>(n);
  unsigned threads = std::max(1u, std::thread::hardware_concurrency());
  std::vector<std::thread> workers;
  for (unsigned t = 0; t < threads; ++t) {
    workers.emplace_back([&, t] {
      for (std::uint32_t z = t; z < n; z += threads) {
        for (std::uint32_t y = 0; y < n; ++y) {
          for (std::uint32_t x = 0; x < n; ++x) {
            texels[(static_cast<std::size_t>(z) * n + y) * n + x] = pattern(glm::vec3(x, y, z) * cellsPerTexel);
          }
        }
      }
    });
  }
  for (std::thread& worker : workers) worker.join();
  return texels;
}

// A cube `n` texels on a side, halved: each texel the average of the eight it covers.
std::vector<glm::vec4> halve(const std::vector<glm::vec4>& level, std::uint32_t n) {
  std::uint32_t half = n / 2;
  std::vector<glm::vec4> smaller(static_cast<std::size_t>(half) * half * half);
  for (std::uint32_t z = 0; z < half; ++z) {
    for (std::uint32_t y = 0; y < half; ++y) {
      for (std::uint32_t x = 0; x < half; ++x) {
        glm::vec4 sum(0.0f);
        for (int i = 0; i < 8; ++i) {
          std::size_t at = ((static_cast<std::size_t>(z * 2 + ((i >> 2) & 1)) * n + (y * 2 + ((i >> 1) & 1))) * n) + x * 2 + (i & 1);
          sum += level[at];
        }
        smaller[(static_cast<std::size_t>(z) * half + y) * half + x] = sum / 8.0f;
      }
    }
  }
  return smaller;
}

}  // namespace

std::vector<std::int8_t> makeRockNoise() {
  std::vector<std::int8_t> texels;
  std::vector<glm::vec4> level = fill(noiseAndSlope);
  for (std::uint32_t n = kRockNoiseSize; n >= 1; n /= 2) {
    for (const glm::vec4& value : level) {
      glm::vec4 scaled = glm::clamp(value / kRockNoiseRange, -1.0f, 1.0f) * 127.0f;
      for (int c = 0; c < 4; ++c) texels.push_back(static_cast<std::int8_t>(std::lround(scaled[c])));
    }
    if (n > 1) level = halve(level, n);
  }
  return texels;
}

}  // namespace archipelago::render
