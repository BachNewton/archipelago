#include "landscape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace archipelago::proclab {
namespace {

// The highest and lowest the land is thought to reach where a tile isn't made yet.
constexpr float kLowestGuess = 0.0f, kHighestGuess = 4000.0f;

// How far a point is from a tile's box, in meters.
float distanceTo(glm::vec3 point, TileKey key, float lowest, float highest) {
  float size = key.size();
  glm::vec2 corner = key.corner();
  glm::vec3 low(corner.x, lowest, corner.y), high(corner.x + size, highest, corner.y + size);
  return glm::length(glm::max(glm::max(low - point, point - high), glm::vec3(0.0f)));
}

}  // namespace

Workers::Workers() {
  unsigned count = std::max(1u, std::thread::hardware_concurrency() / 2);
  for (unsigned i = 0; i < count; ++i) threads_.emplace_back([this] { work(); });
}

Workers::~Workers() {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  wanted_.notify_all();
}

void Workers::work() {
  std::unique_lock lock(mutex_);
  auto asked = [&] { return std::ranges::any_of(lands_, [](const Landscape* land) { return !land->queue_.empty(); }); };
  while (true) {
    wanted_.wait(lock, [&] { return stopping_ || asked(); });
    if (stopping_) return;
    // The lands take turns, so a new world being made doesn't stop the one shown from following
    // the camera.
    Landscape* land = nullptr;
    for (std::size_t i = 0; i < lands_.size() && !land; ++i) {
      std::size_t at = (turn_ + i) % lands_.size();
      if (lands_[at]->queue_.empty()) continue;
      land = lands_[at];
      turn_ = at + 1;
    }
    TileKey key = land->queue_.back();
    land->queue_.pop_back();
    land->making_.insert(key);
    lock.unlock();
    std::shared_ptr<const Tile> tile = Tile::make(land->terrain_, key);
    lock.lock();
    land->making_.erase(key);
    land->made_.push_back(std::move(tile));
    finished_.notify_all();
  }
}

Landscape::Landscape(Terrain terrain, std::shared_ptr<Workers> workers) : terrain_(terrain), workers_(std::move(workers)) {
  std::lock_guard lock(workers_->mutex_);
  workers_->lands_.push_back(this);
}

Landscape::~Landscape() {
  std::unique_lock lock(workers_->mutex_);
  std::erase(workers_->lands_, this);
  workers_->finished_.wait(lock, [&] { return making_.empty(); });
}

void Landscape::update(glm::vec3 camera, float detail, int finest, IslandContext& context) {
  ++frame_;
  finest_ = finest;
  {
    std::lock_guard lock(workers_->mutex_);
    // A tile made twice (asked for again while it was being handed over) keeps the first, and
    // with it the stitched mesh already made for it.
    for (auto& tile : made_) {
      TileKey key = tile->key;
      tiles_.try_emplace(key, Held{std::move(tile), frame_});
    }
    made_.clear();
  }

  // The nine largest tiles around the camera, then each split as far as the camera's nearness
  // calls for and its finer tiles are made.
  shown_.clear();
  asks_.clear();
  covered_ = true;
  wanting_ = std::numeric_limits<float>::infinity();
  float top = TileKey{kTopLevel}.size();
  int cx = static_cast<int>(std::floor(camera.x / top)), cz = static_cast<int>(std::floor(camera.z / top));
  for (int z = cz - 1; z <= cz + 1; ++z) {
    for (int x = cx - 1; x <= cx + 1; ++x) {
      TileKey key{kTopLevel, x, z};
      auto found = tiles_.find(key);
      if (found == tiles_.end()) {
        asks_.push_back({key, 0.0f});
        covered_ = false;
        wanting_ = 0.0f;
      } else {
        visit(found->second, camera, detail, context);
      }
    }
  }
  // Nearer tiles first, so each is drawn before what it hides behind it is shaded, and the order
  // is the same every run.
  std::ranges::sort(shown_, {}, [&](const Shown& shown) {
    return distanceTo(camera, shown.tile->key, shown.tile->lowest, shown.tile->highest);
  });
  stitch();
  // Every mesh shown is kept on the GPU, out of view too, so turning the camera doesn't bring many
  // at once; one not there yet is asked for: a stitched mesh is new where tiles have just split. A
  // world being made has its copied a few a frame, before it's swapped in.
  drawable_ = true;
  for (const Shown& shown : shown_) {
    if (!context.ready(shown.mesh)) drawable_ = false;
    context.prepare(shown.mesh);
  }

  std::erase_if(tiles_, [&](const auto& entry) { return entry.second.used + kKeepFrames < frame_; });

  // The most wanted last, where the workers take from.
  std::ranges::sort(asks_, std::greater{}, &Ask::closeness);
  {
    std::lock_guard lock(workers_->mutex_);
    // Not what's being made, nor what's been made since the hand-over at the top: a worker can
    // finish a tile while this update runs without the lock.
    std::unordered_set<TileKey, TileKeyHash> arrived;
    for (const auto& tile : made_) arrived.insert(tile->key);
    queue_.clear();
    for (const Ask& ask : asks_) {
      if (!making_.contains(ask.key) && !arrived.contains(ask.key)) queue_.push_back(ask.key);
    }
  }
  workers_->wanted_.notify_all();
}

void Landscape::visit(Held& held, glm::vec3 camera, float detail, IslandContext& context) {
  // What the last update showed stays as it was until what replaces it is ready to draw: its
  // stitched meshes may be new, but they're drawn at once.
  auto lastUpdate = [&](std::uint64_t at) { return at != 0 && at + 1 == frame_; };
  bool wasShown = lastUpdate(held.shownAt);
  held.used = frame_;
  held.inTree = frame_;
  const Tile& tile = *held.tile;
  float size = tile.key.size();
  // Its four finer tiles, if they're made, and whether they're all ready to show: in the tree last
  // update, or their meshes on the GPU.
  std::array<Held*, 4> children{};
  bool finer = tile.key.level > 0;
  for (int i = 0; i < 4 && tile.key.level > 0; ++i) {
    auto found = tiles_.find(tile.key.child(i));
    if (found == tiles_.end()) {
      finer = false;
    } else {
      children[static_cast<std::size_t>(i)] = &found->second;
      if (!lastUpdate(found->second.inTree) && !context.ready(found->second.mesh())) finer = false;
    }
  }
  auto showFiner = [&] {
    for (Held* child : children) visit(*child, camera, detail, context);
  };
  if (tile.key.level > finest_ && distanceTo(camera, tile.key, tile.lowest, tile.highest) < detail * size) {
    if (finer) {
      showFiner();
      return;
    }
    for (int i = 0; i < 4; ++i) {
      TileKey child = tile.key.child(i);
      float closeness = distanceTo(camera, child, tile.lowest, tile.highest) / child.size();
      Held* made = children[static_cast<std::size_t>(i)];
      if (!made) {
        asks_.push_back({child, closeness});
      } else {
        made->used = frame_;
        if (context.ready(made->mesh())) continue;
        context.prepare(made->mesh());
      }
      wanting_ = std::min(wanting_, closeness);
    }
  }
  // Coming back after the camera moved off, or once tiles no longer split as finely, it waits for
  // its mesh, the finer tiles under it staying until then.
  if (!wasShown && !context.ready(held.mesh())) {
    context.prepare(held.mesh());
    if (finer) {
      showFiner();
      return;
    }
  }
  held.shownAt = frame_;
  shown_.push_back({held.tile, held.tile->mesh});
}

void Landscape::stitch() {
  std::unordered_map<TileKey, const Tile*, TileKeyHash> showing;
  for (const Shown& shown : shown_) showing[shown.tile->key] = shown.tile.get();
  for (Shown& shown : shown_) {
    const TileKey& key = shown.tile->key;
    float size = key.size();
    glm::vec2 middle = key.corner() + glm::vec2(size * 0.5f);
    // Just across each side's middle, a tile shown at a coarser level covers that whole side.
    static constexpr glm::vec2 kAcross[4] = {{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}};
    std::array<const Tile*, 4> coarser{};
    std::uint32_t levels = 0;
    for (int side = 0; side < 4; ++side) {
      glm::vec2 probe = middle + kAcross[side] * (size * 0.5f + size * 0.25f);
      for (int level = key.level + 1; level <= kTopLevel; ++level) {
        float wide = TileKey{level}.size();
        TileKey there{level, static_cast<int>(std::floor(probe.x / wide)), static_cast<int>(std::floor(probe.y / wide))};
        auto found = showing.find(there);
        if (found == showing.end()) continue;
        coarser[static_cast<std::size_t>(side)] = found->second;
        levels |= static_cast<std::uint32_t>(level - key.level) << (side * 8);
        break;
      }
    }
    Held& held = tiles_.at(key);
    // A tile as it's made is stitched, with nothing coarser beside it and its skirts unpainted.
    if (levels == 0 && seams_ == Tile::Seams{}) {
      held.drawn.reset();
      shown.mesh = shown.tile->mesh;
      continue;
    }
    if (!held.drawn || held.drawnLevels != levels || held.drawnSeams != seams_) {
      held.drawn = shown.tile->drawn(coarser, seams_);
      held.drawnLevels = levels;
      held.drawnSeams = seams_;
    }
    shown.mesh = held.drawn;
  }
}

bool Landscape::settled() {
  std::lock_guard lock(workers_->mutex_);
  return asks_.empty() && making_.empty() && made_.empty();
}

void Landscape::waitForWork() {
  std::unique_lock lock(workers_->mutex_);
  workers_->finished_.wait(lock, [&] { return !made_.empty() || (queue_.empty() && making_.empty()); });
}

}  // namespace archipelago::proclab
