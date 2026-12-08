#pragma once

#include <archipelago/render/scene.hpp>

#include <glm/vec3.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace archipelago::geometry {

// A convex solid: its corners, and its faces, each a flat polygon listing corners
// counter-clockwise as seen from outside.
struct Convex {
  std::vector<glm::vec3> corners;
  std::vector<std::vector<std::uint32_t>> faces;
};

// The smallest convex solid around the points; nothing if they don't enclose any volume, such as
// points all in one plane. It's the same solid the physics makes from the points.
std::optional<Convex> convexHull(std::span<const glm::vec3> points);

// Adds a convex solid's faces to a mesh, each face flat, with its own corners.
void addFlatFaces(const Convex& convex, render::Mesh& mesh);

}  // namespace archipelago::geometry
