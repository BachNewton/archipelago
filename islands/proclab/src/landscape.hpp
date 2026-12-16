#pragma once

#include "land.hpp"

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace archipelago::proclab {

// The land around the camera, as tiles whose size grows with their distance from it: a quadtree,
// whose largest tiles cover hundreds of kilometers and whose smallest are a few hundred meters
// across. Tiles are made on threads of their own; where finer ones aren't made yet, the coarser
// tile over them shows instead, so the land never has a hole and the frame never waits for it.
class Landscape {
 public:
  explicit Landscape(std::uint32_t seed);
  ~Landscape();
  Landscape(const Landscape&) = delete;
  Landscape& operator=(const Landscape&) = delete;

  // Chooses the tiles to show for a camera here, and asks for the finer ones it lacks. A tile splits
  // into four finer ones while the camera is within `detail` of its widths from it: the more
  // detail, the finer the land at every distance, and the more tiles it takes.
  void update(glm::vec3 camera, float detail);
  // Whether every tile the last update asked for is made and in use, so the land shows all the
  // detail it will at this spot.
  bool settled();
  // Waits until a tile asked for is made, or nothing is being made.
  void waitForWork();
  // Whether the largest tiles are all made, so the land shows everywhere, if not finely yet.
  bool covered() const { return covered_; }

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
  static constexpr int kTopLevel = 11;
  // Frames a tile is kept after it was last needed, so flying back and forth doesn't remake it.
  static constexpr std::uint64_t kKeepFrames = 300;

  struct Held {
    std::shared_ptr<const Tile> tile;
    std::uint64_t used = 0;
    // Its mesh as drawn, stitched to the coarser tiles beside it, with how many levels coarser each
    // side's is, four bits a side, and the seams it was made for: it changes only as those do, so
    // it's kept until then.
    std::shared_ptr<const render::Mesh> drawn;
    std::uint32_t drawnLevels = 0;
    Tile::Seams drawnSeams;
  };
  struct Ask {
    TileKey key;
    float closeness;  // its distance in its own widths: the smaller, the more it's wanted
  };

  void visit(Held& held, glm::vec3 camera, float detail);
  void stitch();
  void work();

  Terrain terrain_;
  std::unordered_map<TileKey, Held, TileKeyHash> tiles_;
  std::vector<Shown> shown_;
  Tile::Seams seams_;
  std::vector<Ask> asks_;
  std::uint64_t frame_ = 0;
  bool covered_ = false;

  // Shared with the workers.
  std::mutex mutex_;
  std::condition_variable wanted_, finished_;
  std::vector<TileKey> queue_;  // asked for and not yet started, the most wanted last
  std::unordered_set<TileKey, TileKeyHash> making_;
  std::vector<std::shared_ptr<const Tile>> made_;
  bool stopping_ = false;
  std::vector<std::jthread> workers_;
};

}  // namespace archipelago::proclab
