#pragma once

#include <archipelago/render/scene.hpp>

#include <memory>
#include <vector>

namespace archipelago::skerry {

// The land, made in code: glacier-smoothed granite running down into the sea, split into slabs by
// long straight cracks, with a stony cove of gravel and rounded boulders, and low islands out
// across the water. The rock is colored by where it is, as on the real shore: pink-orange where
// the sea keeps it fresh, grey to black with lichen higher up and on its flat tops, dark in its
// cracks, and brown-green with algae under the water. Meters, y up, the sea's surface at y = 0;
// the shore runs along x, with land toward +z and open water toward -z.
class Shore {
 public:
  Shore();

  // How high the ground is at a point, above (or below) the sea's surface: the rock, the gravel
  // where it lies over the rock, or a boulder.
  float height(float x, float z) const;

  // The ground's height around the shore, for the water to know its depth.
  std::shared_ptr<const render::HeightMap> heights() const { return heights_; }

  std::shared_ptr<const render::Mesh> rock() const { return rock_; }
  // The rock's detail around the cove, laid over its uv (meters in x and z): its cracks, sharp and
  // dark, and its colors, to finer than the rock's points can carry. See Material::overlay.
  std::shared_ptr<const render::Texture> overlay() const { return overlay_; }
  static constexpr glm::vec2 kOverlayCorner{-70.0f, -60.0f};
  static constexpr float kOverlaySize = 128.0f;
  static constexpr float kCrackDepth = 0.06f;  // meters, the overlay's relief
  std::shared_ptr<const render::Mesh> gravel() const { return gravel_; }
  std::shared_ptr<const render::Mesh> boulders() const { return boulders_; }
  // The islands across the water, each its own mesh, already in place.
  const std::vector<std::shared_ptr<const render::Mesh>>& islands() const { return islands_; }

 private:
  // How much of the ground at a point is the cove's gravel, from 0 to 1.
  float graveliness(float x, float z) const;
  // The rock's surface, which sinks under the gravel in the cove, and the gravel's, which sinks
  // under the rock at the cove's edges: each shows where it's the higher.
  float rockHeight(float x, float z) const;
  float gravelHeight(float x, float z) const;
  // How far into a crack a point is, 0 on open rock to 1 at a crack's floor: each crack a few
  // centimeters wide, some fainter, some breaking off partway.
  float crack(float x, float z) const;

  struct Dome {
    float x, z;           // its middle
    float length, width;  // its radii, along and across the way the ice moved
    float height;
  };
  struct Boulder {
    glm::vec3 center;  // where its middle is
    glm::vec3 radii;   // across, up and along
  };
  std::vector<Dome> domes_;
  std::vector<Boulder> boulderList_;
  std::shared_ptr<const render::Mesh> rock_, gravel_, boulders_;
  std::shared_ptr<const render::HeightMap> heights_;
  std::shared_ptr<const render::Texture> overlay_;
  std::vector<std::shared_ptr<const render::Mesh>> islands_;
};

}  // namespace archipelago::skerry
