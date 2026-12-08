#include <archipelago/geometry/convex.hpp>

// Jolt.h must come first.
#include <Jolt/Jolt.h>

#include <Jolt/Geometry/ConvexHullBuilder.h>

#include <glm/geometric.hpp>

#include <algorithm>

#include <unordered_map>

namespace archipelago::geometry {

std::optional<Convex> convexHull(std::span<const glm::vec3> points) {
  if (points.size() < 4) return std::nullopt;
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

}  // namespace archipelago::geometry
