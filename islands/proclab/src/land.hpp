#pragma once

#include "erosion.hpp"

#include <archipelago/render/scene.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace archipelago::proclab {

// The world's land as a formula: its height at any point, worked out from the seed and the point
// alone, so any piece of it can be made without making its neighbors.
class Terrain {
 public:
  explicit Terrain(std::uint32_t seed) : seed_(seed) {}

  // The land at a point: its height in meters above sea level, and whether it's in a gully or on
  // a spur between gullies.
  struct Point {
    float height = 0.0f;
    float ridge = 0.0f;  // -1 in a gully's bottom, 1 on a spur's crest, 0 elsewhere
  };
  // x and z in meters.
  Point at(float x, float z) const;
  float height(float x, float z) const { return at(x, z).height; }
  // The ground's color there, linear RGB, from the land there and how steep it is (`up`, the upward
  // part of its normal: 1 level, 0 a wall).
  glm::vec3 color(float x, float z, Point point, float up) const;

  std::uint32_t seed() const { return seed_; }

 private:
  // The land before erosion, with only the mountains' coarser crests, and how deep the gullies
  // carved into it can be there.
  struct Uncarved {
    float height = 0.0f;
    float depth = 0.0f;  // meters
  };
  Uncarved uncarved(glm::vec2 p) const;

  std::uint32_t seed_;
};

// Which square of land a tile covers: at level 0 the smallest, each level up twice as wide, and
// x and z counting tiles of that level from the world's origin.
struct TileKey {
  int level = 0;
  int x = 0;
  int z = 0;

  bool operator==(const TileKey&) const = default;
  float size() const;    // meters along each side
  glm::vec2 corner() const { return glm::vec2(static_cast<float>(x), static_cast<float>(z)) * size(); }
  TileKey child(int i) const { return {level - 1, x * 2 + (i & 1), z * 2 + (i >> 1)}; }
};

struct TileKeyHash {
  std::size_t operator()(const TileKey& key) const;
};

// A square of the land, the same grid of cells at every level, so finer tiles are smaller ones.
struct Tile {
  static constexpr int kCells = 32;           // cells along each side
  // Meters across a level-0 tile's cells, the finest the land can be made: how fine it's made is
  // the Landscape's to choose.
  static constexpr float kFinestCell = 0.25f;
  // The mesh's colors are shares of this, the brightest the land gets (snow's), so they keep their
  // darkest steps in 8 bits: the model's color gives it back.
  static constexpr float kBrightest = 0.8f;

  TileKey key;
  std::shared_ptr<const render::Mesh> mesh;  // in meters from the tile's corner, at height 0
  float lowest = 0.0f, highest = 0.0f;        // its land's height range

  // Works the tile out from the terrain, alone: each tile is made from the formula, never from
  // its neighbors, so any can be made on any thread at any time.
  static std::shared_ptr<const Tile> make(const Terrain& terrain, TileKey key);

  // How a tile's edges are drawn, for the debug menu's seam switches.
  struct Seams {
    bool stitch = true;        // laid onto coarser tiles beside it, with shallow skirts
    bool showSkirts = false;   // skirts magenta, to see where they show
    bool operator==(const Seams&) const = default;
  };

  // The mesh with its edges laid onto the coarser tiles beside it, one for each side or none where
  // the tile beside it is as fine or finer: along such an edge, the points between the coarser
  // tile's own take their height, facing and color from the coarser tile's edge, so the two meet
  // with no step between them. The sides go along z = 0, x = far, z = far and x = 0. Unstitched, the
  // edges follow the land and the skirts hang a cell and a half to cover the steps between tiles.
  std::shared_ptr<const render::Mesh> drawn(const std::array<const Tile*, 4>& coarser, Seams seams) const;
};

}  // namespace archipelago::proclab
