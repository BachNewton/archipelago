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

// A flat plane dividing space; the solid side is where dot(normal, point) <= offset.
struct Plane {
  glm::vec3 normal;
  float offset;
};

// The smallest convex solid around the points; nothing if they don't enclose any volume, such as
// points all in one plane. It's the same solid the physics makes from the points.
std::optional<Convex> convexHull(std::span<const glm::vec3> points);

// Adds a convex solid's faces to a mesh, each face flat, with its own corners.
void addFlatFaces(const Convex& convex, render::Mesh& mesh);

// What's left of a convex solid on the plane's solid side, with a new face along the cut; nothing
// if none of it is.
std::optional<Convex> clip(const Convex& convex, const Plane& plane);

float volume(const Convex& convex);
glm::vec3 centroid(const Convex& convex);

// Whether two convex solids overlap or come within `gap` of each other. Only their faces' directions
// are tried as ways to separate them, so two solids close edge to edge can count as touching.
bool touching(const Convex& a, const Convex& b, float gap);

}  // namespace archipelago::geometry
