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

Landscape::Landscape(std::uint32_t seed) : terrain_(seed) {
  // Half the cores: the machine is shared, and the frame needs some.
  unsigned count = std::max(1u, std::thread::hardware_concurrency() / 2);
  for (unsigned i = 0; i < count; ++i) workers_.emplace_back([this] { work(); });
}

Landscape::~Landscape() {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  wanted_.notify_all();
}

void Landscape::update(glm::vec3 camera, float detail) {
  ++frame_;
  {
    std::lock_guard lock(mutex_);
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
  float top = TileKey{kTopLevel}.size();
  int cx = static_cast<int>(std::floor(camera.x / top)), cz = static_cast<int>(std::floor(camera.z / top));
  for (int z = cz - 1; z <= cz + 1; ++z) {
    for (int x = cx - 1; x <= cx + 1; ++x) {
      TileKey key{kTopLevel, x, z};
      auto found = tiles_.find(key);
      if (found == tiles_.end()) {
        asks_.push_back({key, 0.0f});
        covered_ = false;
      } else {
        visit(found->second, camera, detail);
      }
    }
  }
  // Nearer tiles first, so each is drawn before what it hides behind it is shaded, and the order
  // is the same every run.
  std::ranges::sort(shown_, {}, [&](const Shown& shown) {
    return distanceTo(camera, shown.tile->key, shown.tile->lowest, shown.tile->highest);
  });
  stitch();

  std::erase_if(tiles_, [&](const auto& entry) { return entry.second.used + kKeepFrames < frame_; });

  // The most wanted last, where the workers take from.
  std::ranges::sort(asks_, std::greater{}, &Ask::closeness);
  {
    std::lock_guard lock(mutex_);
    // Not what's being made, nor what's been made since the hand-over at the top: a worker can
    // finish a tile while this update runs without the lock.
    std::unordered_set<TileKey, TileKeyHash> arrived;
    for (const auto& tile : made_) arrived.insert(tile->key);
    queue_.clear();
    for (const Ask& ask : asks_) {
      if (!making_.contains(ask.key) && !arrived.contains(ask.key)) queue_.push_back(ask.key);
    }
  }
  wanted_.notify_all();
}

void Landscape::visit(Held& held, glm::vec3 camera, float detail) {
  held.used = frame_;
  const Tile& tile = *held.tile;
  float size = tile.key.size();
  if (tile.key.level > 0 && distanceTo(camera, tile.key, tile.lowest, tile.highest) < detail * size) {
    std::array<Held*, 4> children{};
    bool ready = true;
    for (int i = 0; i < 4; ++i) {
      TileKey child = tile.key.child(i);
      auto found = tiles_.find(child);
      if (found == tiles_.end()) {
        ready = false;
        asks_.push_back({child, distanceTo(camera, child, tile.lowest, tile.highest) / child.size()});
      } else {
        found->second.used = frame_;
        children[i] = &found->second;
      }
    }
    if (ready) {
      for (Held* child : children) visit(*child, camera, detail);
      return;
    }
  }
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
        levels |= static_cast<std::uint32_t>(level - key.level) << (side * 4);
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
  std::lock_guard lock(mutex_);
  return asks_.empty() && making_.empty() && made_.empty();
}

void Landscape::waitForWork() {
  std::unique_lock lock(mutex_);
  finished_.wait(lock, [&] { return !made_.empty() || (queue_.empty() && making_.empty()); });
}

void Landscape::work() {
  std::unique_lock lock(mutex_);
  while (true) {
    wanted_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
    if (stopping_) return;
    TileKey key = queue_.back();
    queue_.pop_back();
    making_.insert(key);
    lock.unlock();
    std::shared_ptr<const Tile> tile = Tile::make(terrain_, key);
    lock.lock();
    making_.erase(key);
    made_.push_back(std::move(tile));
    finished_.notify_all();
  }
}

}  // namespace archipelago::proclab
