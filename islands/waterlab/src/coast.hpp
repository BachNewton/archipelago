#pragma once

#include <archipelago/render/scene.hpp>

#include <array>
#include <memory>
#include <vector>

namespace archipelago::waterlab {

// The lab's land: one straight coast along x, the sea toward -z and the land toward +z, with five
// test shores side by side along it, each about 50 meters wide, blending into the next. Plain grey
// shapes, as Sky Lab's floor is: how land looks is Rock Lab's, and here only the water's meeting
// with it is judged, so the land says only whether it's sand or rock. The coast and the seabed run
// on to the horizon both ways.
class Coast {
 public:
  struct Shore {
    const char* name;
    float x;  // where along the coast its middle is
  };
  static constexpr std::array<Shore, 5> kShores{{
      {"Gentle slope", -100.0f},
      {"Rock slab", -50.0f},
      {"Rock face", 0.0f},
      {"Shelf and drop-off", 50.0f},
      {"Boulders in the shallows", 100.0f},
  }};

  Coast();

  // The ground's height at a point, boulders included; and the bed's, under them.
  float height(float x, float z) const;
  float bed(float x, float z) const { return groundHeight(x, z); }

  // The land in two parts, by what it's made of: sand under the gentle slope and the boulders, and
  // on past either end of the coast; rock under the slab, the face and the shelf.
  std::shared_ptr<const render::Mesh> sand() const { return sand_; }
  std::shared_ptr<const render::Mesh> rock() const { return rock_; }
  std::shared_ptr<const render::Mesh> boulders() const { return boulders_; }
  // The ground's heights around the shores, for the water to know its depth.
  std::shared_ptr<const render::HeightMap> heights() const { return heights_; }

 private:
  struct Boulder {
    glm::vec3 center;
    glm::vec3 radii;
  };
  float groundHeight(float x, float z) const;  // without the boulders

  std::vector<Boulder> stones_;
  std::shared_ptr<const render::Mesh> sand_, rock_, boulders_;
  std::shared_ptr<const render::HeightMap> heights_;
};

}  // namespace archipelago::waterlab
