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

// A flaw: an old crack hidden in the rock from its past, a flat disc. Big ones give way far more
// easily than the rock around them, so a blast can split the rock along one well beyond its crater.
struct Flaw {
  glm::vec3 center;
  glm::vec3 normal;  // of unit length
  float radius;      // meters
};

// A blast: energy let loose at a point on the rock, and the rock it meets. How it breaks follows
// from these alone: how far the rock breaks, how big the pieces come out and how fast they fly.
// The same blast breaks a big rock into a crater and shatters a small piece whole.
struct Blast {
  float energy = 1.2e6f;     // joules let loose
  float strength = 1.0e5f;   // joules it takes to break a cubic meter of the rock
  float motionShare = 0.05f; // the share of the energy left after breaking that sets pieces moving
  float smallest = 0.35f;    // meters: no piece comes out smaller, and smaller pieces don't break
  float grain = 0.1f;          // meters: the tiny cracks all rock is full of, which set its strength
  float lockedEnergy = 500.0f; // joules a square meter of crack lets go when a flaw gives way: the
                               // stress the rock has held since its past, which springs it apart

  // Whether a flaw `size` across gives way when the blast reaches it from `distance` away. A crack
  // runs once the stress on it beats the rock, and the stress a crack feels grows with its size: a
  // flaw the size of the grain takes the rock's full strength, one ten times bigger a tenth of it.
  bool cracks(float distance, float size) const;

  // The energy reaching each cubic meter `distance` from the blast's center: the blast's energy
  // spread over the half ball of rock within that distance.
  float energyAt(float distance) const;
  // How far the rock breaks: where the energy thins to the rock's strength.
  float radius() const;
  // How big the pieces come out `distance` from the center: as big as the broken zone's radius at
  // its edge, smaller nearer the center by distance to the power 5/3, as in rock broken by a
  // sudden blast, down to the smallest piece.
  float pieceSize(float distance) const;
  // How fast rock `distance` from the center is sent flying: its share of the energy beyond what
  // broke it, as motion. Rock at the edge barely moves; rock near the center flies fast.
  float speedAt(float distance, float density) const;
};

// What one blast does to one piece, worked out in the piece's own space: the fragments blown out
// of it, and what's left, each a group of parts that holds together.
struct Breakup {
  struct Group {
    Parts parts;
    bool fragment;            // blown out of the broken zone; otherwise what's left outside it
    std::vector<Flaw> flaws;  // the flaws that run through it, which it keeps
  };
  // A flaw that gave way and split what's left, and the groups on each side of it, which its
  // locked-in stress pushes apart with `energy` joules.
  struct Crack {
    Flaw flaw;
    float energy;
    std::vector<std::size_t> above;  // groups on the side the flaw's normal points to
    std::vector<std::size_t> below;
  };
  std::vector<Group> groups;
  std::vector<Crack> cracks;
  glm::vec3 center;  // the blast's center, where the fragments are thrown from
  // The points the rock was split by: the first `fragmentPoints` make the fragments, the rest are
  // the ring that keeps what's left whole.
  std::vector<glm::vec3> points;
  int fragmentPoints = 0;
};

// Breaks a piece where a blast hits it, at `hit` on its surface facing `normal`: the zone around
// the hit is cut into fragments, finest nearest the hit, and what's left splits into the pieces
// that still hold together. Flaws in the piece that the blast makes give way split what's left
// along them. Nothing if the piece is too small to break or the blast misses it. `seed` makes
// each break different.
std::optional<Breakup> breakUp(const Parts& parts, const std::vector<Flaw>& flaws, glm::vec3 hit, glm::vec3 normal,
                               const Blast& blast, std::uint32_t seed);

// Splits parts into the groups that hold together: parts touching, directly or through others,
// but never across one of `cracks`.
std::vector<Parts> connectedGroups(Parts parts, const std::vector<Flaw>& cracks = {});

// The flaws that run through parts: those whose disc passes within their reach, each cut down to
// no bigger than the parts, since a crack within a piece can't be bigger than the piece.
std::vector<Flaw> flawsWithin(const Parts& parts, const std::vector<Flaw>& flaws);

// The size of a piece: the edge of a cube of the same volume, in meters.
float sizeOf(const Parts& parts);

// A piece's look: every part's faces, flat.
std::shared_ptr<const render::Mesh> meshOf(const Parts& parts);

}  // namespace archipelago::asteroid
