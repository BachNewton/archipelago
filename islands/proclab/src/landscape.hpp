#pragma once

#include "land.hpp"

#include <archipelago/engine/island.hpp>

#include <condition_variable>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace archipelago::proclab {

class Landscape;

// The threads making tiles, shared by every Landscape there is, which take turns: half the cores,
// since the machine is shared and the frame needs some, even while a new world is made beside the
// one shown.
class Workers {
 public:
  Workers();
  ~Workers();
  Workers(const Workers&) = delete;
  Workers& operator=(const Workers&) = delete;

 private:
  friend class Landscape;
  void work();

  std::mutex mutex_;  // guards this and every Landscape's share of the work
  std::condition_variable wanted_, finished_;
  std::vector<Landscape*> lands_;
  std::size_t turn_ = 0;  // the land whose turn is next
  bool stopping_ = false;
  std::vector<std::jthread> threads_;
};

// The land around the camera, as tiles whose size grows with their distance from it: a quadtree,
// whose largest tiles cover hundreds of kilometers and whose smallest are a few tens of meters
// across. Tiles are made by the workers; where finer ones aren't made yet, or their meshes aren't
// on the GPU yet, the coarser tile over them shows instead, so the land never has a hole and the
// frame never waits for it.
class Landscape {
 public:
  Landscape(Terrain terrain, std::shared_ptr<Workers> workers);
  // Waits for the tiles being made for it, a few milliseconds, then frees every tile it holds.
  ~Landscape();
  Landscape(const Landscape&) = delete;
  Landscape& operator=(const Landscape&) = delete;

  // Chooses the tiles to show for a camera here, and asks for the finer ones it lacks. A tile splits
  // into four finer ones while the camera is within `detail` of its widths from it, once all four
  // are made and their meshes are on the GPU: the more detail, the finer the land at every
  // distance, and the more tiles it takes. No tile splits below level `finest`, whose cells are
  // 2^finest times Tile::kFinestCell across: how fine the land nearest the camera is.
  void update(glm::vec3 camera, float detail, int finest, IslandContext& context);
  // Whether every tile the last update asked for is made and in use, so the land shows all the
  // detail it will at this spot.
  bool settled();
  // Waits until a tile asked for is made, or nothing is being made.
  void waitForWork();
  // Whether the largest tiles are all made, so the land shows everywhere, if not finely yet.
  bool covered() const { return covered_; }
  // How near the camera the nearest tile the last update wanted and couldn't show yet is, in that
  // tile's own widths: infinite when it showed every tile it wanted.
  float wanting() const { return wanting_; }
  // Whether the meshes of every tile shown are on the GPU, ready to draw.
  bool drawable() const { return drawable_; }

  // A tile shown, and its mesh stitched to the coarser tiles beside it.
  struct Shown {
    std::shared_ptr<const Tile> tile;
    std::shared_ptr<const render::Mesh> mesh;
  };
  const std::vector<Shown>& shown() const { return shown_; }
  // How tiles' edges are drawn, the tiles shown redrawn at once, frozen or not.
  void setSeams(Tile::Seams seams) {
    if (seams == seams_) return;
    seams_ = seams;
    stitch();
  }
  const Terrain& terrain() const { return terrain_; }

 private:
  // The largest tiles' level: 524 km across, so the nine around the camera reach far past where
  // the air hides the land from any height.
  static constexpr int kTopLevel = 16;
  // Frames a tile is kept after it was last needed, so flying back and forth doesn't remake it.
  static constexpr std::uint64_t kKeepFrames = 300;

  struct Held {
    // The mesh it's drawn with: stitched, or as made.
    const std::shared_ptr<const render::Mesh>& mesh() const { return drawn ? drawn : tile->mesh; }

    std::shared_ptr<const Tile> tile;
    std::uint64_t used = 0;
    // The last update that had it in the tree shown, itself or finer tiles under it, and that showed
    // it itself.
    std::uint64_t inTree = 0, shownAt = 0;
    // Its mesh as drawn, stitched to the coarser tiles beside it, with how many levels coarser each
    // side's is, eight bits a side, and the seams it was made for: it changes only as those do, so
    // it's kept until then.
    std::shared_ptr<const render::Mesh> drawn;
    std::uint32_t drawnLevels = 0;
    Tile::Seams drawnSeams;
  };
  struct Ask {
    TileKey key;
    float closeness;  // its distance in its own widths: the smaller, the more it's wanted
  };

  void visit(Held& held, glm::vec3 camera, float detail, IslandContext& context);
  void stitch();

  Terrain terrain_;
  std::unordered_map<TileKey, Held, TileKeyHash> tiles_;
  std::vector<Shown> shown_;
  Tile::Seams seams_;
  std::vector<Ask> asks_;
  std::uint64_t frame_ = 0;
  int finest_ = 0;  // the level no tile splits below, as the last update was asked
  bool covered_ = false;
  float wanting_ = std::numeric_limits<float>::infinity();
  bool drawable_ = false;

  // Shared with the workers, under their mutex.
  std::shared_ptr<Workers> workers_;
  std::vector<TileKey> queue_;  // asked for and not yet started, the most wanted last
  std::unordered_set<TileKey, TileKeyHash> making_;
  std::vector<std::shared_ptr<const Tile>> made_;

  friend class Workers;
};

}  // namespace archipelago::proclab
