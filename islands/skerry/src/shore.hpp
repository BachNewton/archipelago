#pragma once

#include <archipelago/render/scene.hpp>

#include <memory>
#include <vector>

namespace archipelago::skerry {

// The land, made in code: glacier-smoothed granite running down into the sea, with a sandy cove,
// and low islands out across the water. Meters, y up, the sea's surface at y = 0; the shore runs
// along x, with land toward +z and open water toward -z.
class Shore {
 public:
  Shore();

  // How high the ground is at a point, above (or below) the sea's surface: the rock, or the sand
  // where it lies over the rock.
  float height(float x, float z) const;

  std::shared_ptr<const render::Mesh> rock() const { return rock_; }
  std::shared_ptr<const render::Mesh> sand() const { return sand_; }
  // The islands across the water, each its own mesh, already in place.
  const std::vector<std::shared_ptr<const render::Mesh>>& islands() const { return islands_; }

 private:
  // How much of the ground at a point is the cove's sand, from 0 to 1.
  float sandiness(float x, float z) const;
  // The rock's surface, which sinks under the sand in the cove, and the sand's, which sinks under
  // the rock at the cove's edges: each shows where it's the higher, so rocks poke up through the
  // sand as they do on a real beach.
  float rockHeight(float x, float z) const;
  float sandHeight(float x, float z) const;

  struct Dome {
    float x, z;        // its middle
    float length, width;  // its radii, along and across the way the ice moved
    float height;
  };
  std::vector<Dome> domes_;
  std::shared_ptr<const render::Mesh> rock_, sand_;
  std::vector<std::shared_ptr<const render::Mesh>> islands_;
};

}  // namespace archipelago::skerry
