#pragma once

#include <archipelago/render/scene.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace archipelago::proclab {

// The world's land as a formula: its height at any point, worked out from the seed and the point
// alone, so any piece of it can be made without making its neighbors.
class Terrain {
 public:
  // With `cutDetail`, land sampled at points a cell apart leaves out the detail too fine for them to
  // show (see height).
  explicit Terrain(std::uint32_t seed, bool cutDetail = false) : seed_(seed), cutDetail_(cutDetail) {}

  // Meters above sea level at a point, x and z in meters. Sampled with others `cell` meters apart, as
  // a tile's points are, a terrain that cuts detail leaves out the noise's octaves finer than two
  // cells, fading out those between two and four, so a coarse tile shows the land's broad shape
  // rather than chance points on its finest bumps, and does less work for it.
  float height(float x, float z, float cell = 0.0f) const;
  // The ground's color there, linear RGB, from its height and how steep it is (`up`, the upward
  // part of its normal: 1 level, 0 a wall).
  glm::vec3 color(float x, float z, float height, float up) const;

  std::uint32_t seed() const { return seed_; }
  bool cutsDetail() const { return cutDetail_; }

 private:
  std::uint32_t seed_;
  bool cutDetail_;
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
  static constexpr float kFinestCell = 8.0f;  // meters across a level-0 tile's cells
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
