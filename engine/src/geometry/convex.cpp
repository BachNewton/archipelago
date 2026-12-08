#include <archipelago/geometry/convex.hpp>

// Jolt.h must come first.
#include <Jolt/Jolt.h>

#include <Jolt/Geometry/ConvexHullBuilder.h>

#include <glm/geometric.hpp>

#include <algorithm>

#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>

namespace archipelago::geometry {

std::optional<Convex> convexHull(std::span<const glm::vec3> points) {
  if (points.size() < 4) return std::nullopt;
  // Jolt's containers need its allocator, even with no physics world around.
  static const bool allocatorReady = (JPH::RegisterDefaultAllocator(), true);
  (void)allocatorReady;
  JPH::ConvexHullBuilder::Positions positions;
  positions.reserve(points.size());
  for (glm::vec3 point : points) positions.push_back(JPH::Vec3(point.x, point.y, point.z));
  JPH::ConvexHullBuilder builder(positions);
  const char* error = nullptr;
  JPH::ConvexHullBuilder::EResult result = builder.Initialize(static_cast<int>(points.size()), 1.0e-4f, error);
  if (result != JPH::ConvexHullBuilder::EResult::Success && result != JPH::ConvexHullBuilder::EResult::MaxVerticesReached) {
    return std::nullopt;
  }

  // Only the points the hull uses become corners.
  Convex convex;
  std::unordered_map<int, std::uint32_t> cornerOf;
  for (const JPH::ConvexHullBuilder::Face* face : builder.GetFaces()) {
    if (face->mRemoved) continue;
    std::vector<std::uint32_t> polygon;
    const JPH::ConvexHullBuilder::Edge* edge = face->mFirstEdge;
    do {
      auto [it, added] = cornerOf.try_emplace(edge->mStartIdx, static_cast<std::uint32_t>(convex.corners.size()));
      if (added) convex.corners.push_back(points[static_cast<std::size_t>(edge->mStartIdx)]);
      polygon.push_back(it->second);
      edge = edge->mNextEdge;
    } while (edge != face->mFirstEdge);
    if (polygon.size() >= 3) convex.faces.push_back(std::move(polygon));
  }
  if (convex.faces.size() < 4) return std::nullopt;

  // Every face counter-clockwise seen from outside, whichever way the builder listed it.
  glm::vec3 center(0.0f);
  for (glm::vec3 corner : convex.corners) center += corner;
  center /= static_cast<float>(convex.corners.size());
  for (std::vector<std::uint32_t>& polygon : convex.faces) {
    glm::vec3 normal(0.0f);
    glm::vec3 middle(0.0f);
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      glm::vec3 a = convex.corners[polygon[i]];
      glm::vec3 b = convex.corners[polygon[(i + 1) % polygon.size()]];
      normal += glm::cross(a, b);
      middle += a;
    }
    middle /= static_cast<float>(polygon.size());
    if (glm::dot(normal, middle - center) < 0.0f) std::ranges::reverse(polygon);
  }
  return convex;
}

void addFlatFaces(const Convex& convex, render::Mesh& mesh) {
  for (const std::vector<std::uint32_t>& polygon : convex.faces) {
    glm::vec3 normal(0.0f);
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      normal += glm::cross(convex.corners[polygon[i]], convex.corners[polygon[(i + 1) % polygon.size()]]);
    }
    float length = glm::length(normal);
    if (length <= 0.0f) continue;
    normal /= length;
    auto base = static_cast<std::uint32_t>(mesh.vertices.size());
    for (std::uint32_t corner : polygon) mesh.vertices.push_back({convex.corners[corner], normal});
    for (std::uint32_t i = 1; i + 1 < polygon.size(); ++i) {
      mesh.indices.insert(mesh.indices.end(), {base, base + i, base + i + 1});
    }
  }
}

namespace {

// How far from a plane a point still counts as on it, in meters.
constexpr float kOnPlane = 1.0e-4f;

glm::vec3 faceNormal(const Convex& convex, const std::vector<std::uint32_t>& polygon) {
  glm::vec3 normal(0.0f);
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    normal += glm::cross(convex.corners[polygon[i]], convex.corners[polygon[(i + 1) % polygon.size()]]);
  }
  float length = glm::length(normal);
  return length > 0.0f ? normal / length : glm::vec3(0.0f);
}

}  // namespace

std::optional<Convex> clip(const Convex& convex, const Plane& plane) {
  std::vector<float> distance(convex.corners.size());
  bool anyOut = false;
  bool anyIn = false;
  for (std::size_t i = 0; i < convex.corners.size(); ++i) {
    distance[i] = glm::dot(plane.normal, convex.corners[i]) - plane.offset;
    anyOut |= distance[i] > kOnPlane;
    anyIn |= distance[i] < -kOnPlane;
  }
  if (!anyOut) return convex;
  if (!anyIn) return std::nullopt;

  Convex result;
  // The corners kept, and the new ones where edges cross the plane, each made once.
  std::vector<std::int64_t> kept(convex.corners.size(), -1);
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> crossings;
  std::vector<std::uint32_t> onPlane;
  auto keep = [&](std::uint32_t corner) {
    if (kept[corner] < 0) {
      kept[corner] = static_cast<std::int64_t>(result.corners.size());
      result.corners.push_back(convex.corners[corner]);
      if (distance[corner] >= -kOnPlane) onPlane.push_back(static_cast<std::uint32_t>(kept[corner]));
    }
    return static_cast<std::uint32_t>(kept[corner]);
  };
  auto cross = [&](std::uint32_t a, std::uint32_t b) {
    auto key = std::minmax(a, b);
    auto [it, added] = crossings.try_emplace({key.first, key.second}, static_cast<std::uint32_t>(result.corners.size()));
    if (added) {
      float t = distance[a] / (distance[a] - distance[b]);
      result.corners.push_back(glm::mix(convex.corners[a], convex.corners[b], t));
      onPlane.push_back(it->second);
    }
    return it->second;
  };

  for (const std::vector<std::uint32_t>& polygon : convex.faces) {
    std::vector<std::uint32_t> face;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      std::uint32_t a = polygon[i];
      std::uint32_t b = polygon[(i + 1) % polygon.size()];
      if (distance[a] <= kOnPlane) face.push_back(keep(a));
      if ((distance[a] < -kOnPlane && distance[b] > kOnPlane) || (distance[a] > kOnPlane && distance[b] < -kOnPlane)) {
        face.push_back(cross(a, b));
      }
    }
    if (face.size() >= 3) result.faces.push_back(std::move(face));
  }

  // The new face along the cut: every corner on the plane, in order around it, counter-clockwise
  // seen from the side that's cut away.
  std::ranges::sort(onPlane);
  onPlane.erase(std::ranges::unique(onPlane).begin(), onPlane.end());
  if (onPlane.size() >= 3) {
    glm::vec3 middle(0.0f);
    for (std::uint32_t corner : onPlane) middle += result.corners[corner];
    middle /= static_cast<float>(onPlane.size());
    glm::vec3 helper = std::abs(plane.normal.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 u = glm::normalize(glm::cross(helper, plane.normal));
    glm::vec3 v = glm::cross(plane.normal, u);
    std::ranges::sort(onPlane, {}, [&](std::uint32_t corner) {
      glm::vec3 offset = result.corners[corner] - middle;
      return std::atan2(glm::dot(offset, v), glm::dot(offset, u));
    });
    result.faces.push_back(std::move(onPlane));
  }
  if (result.faces.size() < 4) return std::nullopt;
  return result;
}

float volume(const Convex& convex) {
  float total = 0.0f;
  for (const std::vector<std::uint32_t>& polygon : convex.faces) {
    glm::vec3 a = convex.corners[polygon[0]];
    for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
      total += glm::dot(a, glm::cross(convex.corners[polygon[i]], convex.corners[polygon[i + 1]]));
    }
  }
  return total / 6.0f;
}

glm::vec3 centroid(const Convex& convex) {
  // Each face's triangles make tetrahedra with the origin; their centroids, weighted by volume.
  glm::vec3 sum(0.0f);
  float total = 0.0f;
  for (const std::vector<std::uint32_t>& polygon : convex.faces) {
    glm::vec3 a = convex.corners[polygon[0]];
    for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
      glm::vec3 b = convex.corners[polygon[i]];
      glm::vec3 c = convex.corners[polygon[i + 1]];
      float tetrahedron = glm::dot(a, glm::cross(b, c));
      sum += tetrahedron * (a + b + c) / 4.0f;
      total += tetrahedron;
    }
  }
  if (std::abs(total) < 1e-12f) {
    glm::vec3 average(0.0f);
    for (glm::vec3 corner : convex.corners) average += corner;
    return average / static_cast<float>(std::max<std::size_t>(convex.corners.size(), 1));
  }
  return sum / total;
}

bool touching(const Convex& a, const Convex& b, float gap) {
  // Separated if all of one solid lies beyond one of the other's faces.
  auto separates = [gap](const Convex& from, const Convex& other) {
    for (const std::vector<std::uint32_t>& polygon : from.faces) {
      glm::vec3 normal = faceNormal(from, polygon);
      float face = glm::dot(normal, from.corners[polygon[0]]);
      float nearest = std::numeric_limits<float>::max();
      for (glm::vec3 corner : other.corners) nearest = std::min(nearest, glm::dot(normal, corner));
      if (nearest > face + gap) return true;
    }
    return false;
  };
  return !separates(a, b) && !separates(b, a);
}

}  // namespace archipelago::geometry
