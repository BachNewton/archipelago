#pragma once

#include <archipelago/render/scene.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace archipelago::proclab {

// The world's land as a formula: its height at any point, worked out from the seed and the point
// alone, so any piece of it can be made without making its neighbors.
class Terrain {
 public:
  explicit Terrain(std::uint32_t seed) : seed_(seed) {}

  // Meters above sea level at a point, x and z in meters.
  float height(float x, float z) const;
  // The ground's color there, linear RGB, from its height and how steep it is (`up`, the upward
  // part of its normal: 1 level, 0 a wall).
  glm::vec3 color(float x, float z, float height, float up) const;

  std::uint32_t seed() const { return seed_; }

 private:
  std::uint32_t seed_;
};

// A square of the land, centered on the origin, sampled on a grid and made into a mesh to draw.
class Patch {
 public:
  static constexpr float kSize = 20000.0f;        // meters along each side
  static constexpr std::uint32_t kPoints = 1001;  // grid points along each side: one every 20 m
  // The mesh's colors are shares of this, the brightest the land gets (snow's), so they keep their
  // darkest steps in 8 bits: the model's color gives it back.
  static constexpr float kBrightest = 0.8f;

  // Works the patch out from the terrain, on every core: it takes a moment, so call it away from
  // the frame.
  static std::shared_ptr<const Patch> generate(const Terrain& terrain);

  // The ground's height under a point, between the grid's points; 0 off the patch.
  float heightAt(float x, float z) const;
  // The highest point on the patch.
  glm::vec3 summit() const { return summit_; }
  std::shared_ptr<const render::Mesh> mesh() const { return mesh_; }
  std::uint32_t seed() const { return seed_; }

 private:
  std::uint32_t seed_ = 0;
  std::vector<float> heights_;  // kPoints × kPoints, in rows along x, row by row along z
  glm::vec3 summit_{0.0f};
  std::shared_ptr<const render::Mesh> mesh_;
};

}  // namespace archipelago::proclab
