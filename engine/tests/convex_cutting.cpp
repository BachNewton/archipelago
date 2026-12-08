// Checks cutting convex solids: whatever planes cut a solid, its pieces add up to it, each piece
// is a closed solid, and pieces cut apart still touch.

#include <archipelago/geometry/convex.hpp>

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace {

using namespace archipelago;

int failures = 0;

void expect(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAILED: %s\n", what);
    ++failures;
  }
}

bool near(float a, float b, float tolerance) { return std::abs(a - b) <= tolerance; }

geometry::Convex cube(glm::vec3 center, float size) {
  std::vector<glm::vec3> corners;
  for (int i = 0; i < 8; ++i) {
    corners.push_back(center + size * 0.5f * glm::vec3((i & 1) ? 1 : -1, (i & 2) ? 1 : -1, (i & 4) ? 1 : -1));
  }
  return *geometry::convexHull(corners);
}

// Every edge of a closed solid belongs to two faces, once in each direction.
bool closed(const geometry::Convex& convex) {
  int open = 0;
  for (const auto& face : convex.faces) {
    for (std::size_t i = 0; i < face.size(); ++i) {
      std::uint32_t a = face[i];
      std::uint32_t b = face[(i + 1) % face.size()];
      int reverse = 0;
      for (const auto& other : convex.faces) {
        for (std::size_t j = 0; j < other.size(); ++j) {
          if (other[j] == b && other[(j + 1) % other.size()] == a) ++reverse;
        }
      }
      if (reverse != 1) ++open;
    }
  }
  return open == 0;
}

}  // namespace

int main() {
  geometry::Convex box = cube(glm::vec3(0.0f), 1.0f);
  expect(near(geometry::volume(box), 1.0f, 1e-4f), "a unit cube's volume is 1");

  auto left = geometry::clip(box, {{1.0f, 0.0f, 0.0f}, 0.2f});
  auto right = geometry::clip(box, {{-1.0f, 0.0f, 0.0f}, -0.2f});
  expect(left && right, "a plane through a cube leaves a piece on each side");
  if (left && right) {
    expect(near(geometry::volume(*left), 0.7f, 1e-4f), "the piece on the solid side is 0.7");
    expect(near(geometry::volume(*right), 0.3f, 1e-4f), "the piece on the other side is 0.3");
    expect(closed(*left) && closed(*right), "both pieces are closed solids");
    expect(geometry::touching(*left, *right, 0.01f), "the two halves touch");
    expect(near(geometry::centroid(*left).x, -0.15f, 1e-4f), "the solid side's centroid is in its middle");
  }
  expect(!geometry::clip(box, {{1.0f, 0.0f, 0.0f}, -2.0f}), "a plane past the cube leaves nothing");
  expect(geometry::clip(box, {{1.0f, 0.0f, 0.0f}, 0.5f}).has_value(), "a plane on a face leaves the cube whole");
  expect(!geometry::touching(box, cube(glm::vec3(3.0f, 0.0f, 0.0f), 1.0f), 0.01f), "cubes apart don't touch");

  // Random solids cut by random planes: the two sides always add up to the whole.
  std::mt19937 random(42);
  std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
  int cuts = 0;
  for (int round = 0; round < 500; ++round) {
    std::vector<glm::vec3> points;
    for (int i = 0; i < 30; ++i) points.push_back({unit(random) * 2.0f, unit(random), unit(random) * 1.5f});
    auto solid = geometry::convexHull(points);
    if (!solid) continue;
    glm::vec3 normal = glm::normalize(glm::vec3(unit(random), unit(random), unit(random)));
    float offset = unit(random) * 0.8f;
    auto inside = geometry::clip(*solid, {normal, offset});
    auto outside = geometry::clip(*solid, {-normal, -offset});
    float whole = geometry::volume(*solid);
    float parts = (inside ? geometry::volume(*inside) : 0.0f) + (outside ? geometry::volume(*outside) : 0.0f);
    if (!near(whole, parts, whole * 1e-3f)) {
      std::printf("round %d: whole %f, pieces %f\n", round, whole, parts);
      expect(false, "the two sides of a cut add up to the whole");
    }
    if (inside && !closed(*inside)) expect(false, "a cut piece is a closed solid");
    ++cuts;
  }
  std::printf("%d random cuts checked\n", cuts);

  if (failures == 0) std::printf("Convex cutting: all checks passed.\n");
  return failures == 0 ? 0 : 1;
}
