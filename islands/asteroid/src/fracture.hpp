#pragma once

#include <archipelago/geometry/convex.hpp>
#include <archipelago/render/scene.hpp>

#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace archipelago::asteroid {

// A piece of rock as overlapping convex parts, in the piece's own space.
using Parts = std::vector<geometry::Convex>;

struct BlastSettings {
  float radius = 1.5f;     // how far from the hit the rock breaks, in meters
  int fragments = 16;      // how many fragments the broken zone splits into, at most
  float smallest = 0.35f;  // pieces smaller than this, in meters, don't break
};

// What one blast does to one piece, worked out in the piece's own space: the fragments blown out
// of it, and what's left, each a group of parts that holds together.
struct Breakup {
  struct Group {
    Parts parts;
    bool fragment;  // blown out of the broken zone; otherwise what's left outside it
  };
  std::vector<Group> groups;
  glm::vec3 center;  // the blast's center, where the fragments are thrown from
};

// Breaks a piece where a blast hits it, at `hit` on its surface facing `normal`: the zone around
// the hit is cut into fragments, finest nearest the hit, and what's left splits into the pieces
// that still hold together. Nothing if the piece is too small to break or the blast misses it.
// `seed` makes each break different.
std::optional<Breakup> breakUp(const Parts& parts, glm::vec3 hit, glm::vec3 normal, const BlastSettings& settings,
                               std::uint32_t seed);

// Splits parts into the groups that hold together: parts touching, directly or through others.
std::vector<Parts> connectedGroups(Parts parts);

// The size of a piece: the edge of a cube of the same volume, in meters.
float sizeOf(const Parts& parts);

// A piece's look: every part's faces, flat.
std::shared_ptr<const render::Mesh> meshOf(const Parts& parts);

}  // namespace archipelago::asteroid
