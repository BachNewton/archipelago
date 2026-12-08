#include "fracture.hpp"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <random>

namespace archipelago::asteroid {
namespace {

// Pieces of a cut smaller than this, in cubic meters, are dust: too small to keep.
constexpr float kDust = 1.0e-4f;
// Parts this close, in meters, hold together.
constexpr float kContact = 0.005f;
// The most points one blast splits rock by, so a blast far stronger than the rock can't stall the
// break: past this, the finest pieces come out bigger than the energy alone would make them.
constexpr int kMostPoints = 200;

glm::vec3 randomDirection(std::mt19937& random) {
  std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
  std::uniform_real_distribution<float> turn(0.0f, 2.0f * std::numbers::pi_v<float>);
  float z = unit(random);
  float angle = turn(random);
  float ring = std::sqrt(1.0f - z * z);
  return {ring * std::cos(angle), ring * std::sin(angle), z};
}

struct Bounds {
  glm::vec3 center;
  float radius;
};

// How far a point is from a flaw's plane, on the side its normal points to when positive.
float sideOf(const Flaw& flaw, glm::vec3 point) { return glm::dot(point - flaw.center, flaw.normal); }

// Whether something within `bounds` reaches a flaw's disc.
bool nearDisc(const Flaw& flaw, glm::vec3 center, float radius) {
  float off = sideOf(flaw, center);
  if (std::abs(off) > radius + kContact) return false;
  glm::vec3 onPlane = center - flaw.normal * off;
  return glm::length(onPlane - flaw.center) <= flaw.radius + radius;
}

// How far a point is from the nearest point of a flaw's disc.
float distanceToDisc(const Flaw& flaw, glm::vec3 point) {
  glm::vec3 onPlane = point - flaw.normal * sideOf(flaw, point);
  glm::vec3 across = onPlane - flaw.center;
  float reach = glm::length(across);
  if (reach > flaw.radius) onPlane = flaw.center + across / reach * flaw.radius;
  return glm::length(point - onPlane);
}

Bounds boundsOf(const geometry::Convex& convex) {
  glm::vec3 center(0.0f);
  for (glm::vec3 corner : convex.corners) center += corner;
  center /= static_cast<float>(std::max<std::size_t>(convex.corners.size(), 1));
  float radius = 0.0f;
  for (glm::vec3 corner : convex.corners) radius = std::max(radius, glm::length(corner - center));
  return {center, radius};
}

// A ball around every corner of the parts.
Bounds boundsOf(const Parts& parts) {
  glm::vec3 center(0.0f);
  std::size_t count = 0;
  for (const auto& part : parts) {
    for (glm::vec3 corner : part.corners) center += corner;
    count += part.corners.size();
  }
  center /= static_cast<float>(std::max<std::size_t>(count, 1));
  float radius = 0.0f;
  for (const auto& part : parts) {
    for (glm::vec3 corner : part.corners) radius = std::max(radius, glm::length(corner - center));
  }
  return {center, radius};
}

}  // namespace

bool Blast::cracks(float distance, float size) const { return energyAt(distance) >= strength * grain / std::max(size, grain); }

std::vector<Flaw> flawsWithin(const Parts& parts, const std::vector<Flaw>& flaws) {
  std::vector<Flaw> within;
  if (flaws.empty()) return within;
  Bounds whole = boundsOf(parts);
  for (const Flaw& flaw : flaws) {
    if (!nearDisc(flaw, whole.center, whole.radius)) continue;
    for (const auto& part : parts) {
      Bounds bounds = boundsOf(part);
      if (!nearDisc(flaw, bounds.center, bounds.radius)) continue;
      // A crack within a piece is no bigger than the piece: what it keeps of the flaw is the
      // disc's part around the piece.
      glm::vec3 onPlane = whole.center - flaw.normal * sideOf(flaw, whole.center);
      glm::vec3 across = onPlane - flaw.center;
      float reach = glm::length(across);
      if (reach > flaw.radius) onPlane = flaw.center + across / reach * flaw.radius;
      within.push_back({onPlane, flaw.normal, std::min(flaw.radius, whole.radius)});
      break;
    }
  }
  return within;
}

float Blast::energyAt(float distance) const {
  float d = std::max(distance, 0.05f);
  return energy / (2.0f / 3.0f * std::numbers::pi_v<float> * d * d * d);
}

float Blast::radius() const { return std::cbrt(energy / (2.0f / 3.0f * std::numbers::pi_v<float> * strength)); }

float Blast::pieceSize(float distance) const {
  float edge = radius();
  return std::max(smallest, edge * std::pow(std::clamp(distance / edge, 0.0f, 1.0f), 5.0f / 3.0f));
}

float Blast::speedAt(float distance, float density) const {
  // No closer than half the smallest piece: nothing that small exists to be thrown.
  float beyond = std::max(energyAt(std::max(distance, smallest * 0.5f)) - strength, 0.0f);
  return std::sqrt(2.0f * motionShare * beyond / density);
}

std::vector<Parts> connectedGroups(Parts parts, const std::vector<Flaw>& cracks) {
  std::vector<Bounds> bounds;
  bounds.reserve(parts.size());
  for (const auto& part : parts) bounds.push_back(boundsOf(part));
  std::vector<std::size_t> parent(parts.size());
  std::iota(parent.begin(), parent.end(), 0);
  auto root = [&](std::size_t i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  };
  for (std::size_t i = 0; i < parts.size(); ++i) {
    for (std::size_t j = i + 1; j < parts.size(); ++j) {
      if (root(i) == root(j)) continue;
      if (glm::length(bounds[i].center - bounds[j].center) > bounds[i].radius + bounds[j].radius + kContact) continue;
      // Parts either side of a crack, where it runs, no longer hold.
      bool split = std::ranges::any_of(cracks, [&](const Flaw& crack) {
        return nearDisc(crack, bounds[i].center, bounds[i].radius) && nearDisc(crack, bounds[j].center, bounds[j].radius) &&
               (sideOf(crack, bounds[i].center) > 0.0f) != (sideOf(crack, bounds[j].center) > 0.0f);
      });
      if (split) continue;
      if (geometry::touching(parts[i], parts[j], kContact)) parent[root(i)] = root(j);
    }
  }
  std::vector<Parts> groups;
  std::vector<std::int64_t> groupOf(parts.size(), -1);
  for (std::size_t i = 0; i < parts.size(); ++i) {
    std::size_t r = root(i);
    if (groupOf[r] < 0) {
      groupOf[r] = static_cast<std::int64_t>(groups.size());
      groups.emplace_back();
    }
    groups[static_cast<std::size_t>(groupOf[r])].push_back(std::move(parts[i]));
  }
  return groups;
}

float sizeOf(const Parts& parts) {
  float total = 0.0f;
  for (const auto& part : parts) total += geometry::volume(part);
  return std::cbrt(std::max(total, 0.0f));
}

std::shared_ptr<const render::Mesh> meshOf(const Parts& parts) {
  auto mesh = std::make_shared<render::Mesh>();
  for (const auto& part : parts) geometry::addFlatFaces(part, *mesh);
  return mesh;
}

std::optional<Breakup> breakUp(const Parts& parts, const std::vector<Flaw>& flaws, glm::vec3 hit, glm::vec3 normal,
                               const Blast& blast, std::uint32_t seed) {
  float pieceSize = sizeOf(parts);
  if (pieceSize < blast.smallest) return std::nullopt;
  std::mt19937 random(seed);
  std::uniform_real_distribution<float> unit(0.0f, 1.0f);
  float radius = blast.radius();

  // The rock splits by which of a set of points it's closest to. Points within the broken zone
  // make the fragments, spaced as far apart as the pieces are big there: close together near the
  // center, sparse at the edge. Points in a ring further out keep the rest whole: what's closest
  // to them stays behind. Where the two meet is the crater's rough edge.
  // The center sits just outside the surface, so the crater is a bowl, widest at its mouth: one
  // centered inside the rock cuts a pocket with an overhanging lip, and fragments wider than the
  // mouth get trapped under it.
  glm::vec3 center = hit + normal * radius * 0.1f;
  // How many points fall at each distance: a shell's volume over the volume of one piece there.
  constexpr int kShells = 128;
  float reachOfPoints = radius * 0.9f;
  std::vector<float> total(kShells + 1, 0.0f);
  for (int i = 0; i < kShells; ++i) {
    float r = (static_cast<float>(i) + 0.5f) / kShells * reachOfPoints;
    float size = blast.pieceSize(r);
    total[static_cast<std::size_t>(i) + 1] =
        total[static_cast<std::size_t>(i)] + 4.0f * std::numbers::pi_v<float> * r * r * (reachOfPoints / kShells) / (size * size * size);
  }
  int count = std::clamp(static_cast<int>(std::lround(total.back())), 2, kMostPoints);
  std::vector<glm::vec3> seeds;
  for (int i = 0; i < count; ++i) {
    // A distance drawn so that each shell gets its share of the points.
    float wanted = unit(random) * total.back();
    auto above = std::upper_bound(total.begin(), total.end(), wanted);
    std::size_t shell = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(above - total.begin() - 1, 0, kShells - 1));
    float within = (wanted - total[shell]) / std::max(total[shell + 1] - total[shell], 1e-12f);
    float r = (static_cast<float>(shell) + within) / kShells * reachOfPoints;
    seeds.push_back(center + randomDirection(random) * r);
  }
  // The ring's points spread evenly around, turned at random, so the crater is bounded all round.
  constexpr int kOuter = 12;
  glm::vec3 axis = randomDirection(random);
  float turn = unit(random) * 2.0f * std::numbers::pi_v<float>;
  glm::vec3 helper = std::abs(axis.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
  glm::vec3 u = glm::normalize(glm::cross(helper, axis));
  glm::vec3 v = glm::cross(axis, u);
  float golden = std::numbers::pi_v<float> * (3.0f - std::sqrt(5.0f));
  for (int i = 0; i < kOuter; ++i) {
    float height = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(kOuter);
    float ring = std::sqrt(1.0f - height * height);
    float angle = golden * static_cast<float>(i) + turn;
    glm::vec3 direction = axis * height + (u * std::cos(angle) + v * std::sin(angle)) * ring;
    seeds.push_back(center + direction * radius * (1.35f + 0.2f * unit(random)));
  }

  // The part of `piece` closer to seed i than to any other.
  auto cellOf = [&](const geometry::Convex& piece, std::size_t i) -> std::optional<geometry::Convex> {
    std::optional<geometry::Convex> cut = piece;
    for (std::size_t j = 0; j < seeds.size() && cut; ++j) {
      if (j == i) continue;
      glm::vec3 between = seeds[j] - seeds[i];
      if (glm::dot(between, between) < 1e-10f) continue;
      cut = geometry::clip(*cut, {between, glm::dot(between, (seeds[i] + seeds[j]) * 0.5f)});
    }
    if (cut && geometry::volume(*cut) <= kDust) return std::nullopt;
    return cut;
  };

  std::vector<Parts> cells(static_cast<std::size_t>(count));
  Parts rest;
  float reach = radius * 1.6f;  // no fragment reaches further from the center than this
  for (const geometry::Convex& part : parts) {
    Bounds bounds = boundsOf(part);
    bool broken = false;
    if (glm::length(bounds.center - center) <= bounds.radius + reach) {
      for (std::size_t i = 0; i < cells.size(); ++i) {
        if (auto piece = cellOf(part, i)) {
          cells[i].push_back(std::move(*piece));
          broken = true;
        }
      }
    }
    // A part the blast doesn't reach stays as it is; one it breaks keeps what's outside the crater.
    if (!broken) {
      rest.push_back(part);
      continue;
    }
    for (std::size_t i = static_cast<std::size_t>(count); i < seeds.size(); ++i) {
      if (auto piece = cellOf(part, i)) rest.push_back(std::move(*piece));
    }
  }

  Breakup breakup;
  breakup.center = center;
  breakup.points = seeds;
  breakup.fragmentPoints = count;
  for (Parts& cell : cells) {
    for (Parts& group : connectedGroups(std::move(cell))) breakup.groups.push_back({std::move(group), true, {}});
  }
  if (breakup.groups.empty()) return std::nullopt;

  // Flaws the blast reaches with enough energy give way: what's left is cut along each, right
  // across its disc. A flaw can't be bigger than the piece holding it.
  std::vector<Flaw> giving;
  for (const Flaw& flaw : flaws) {
    if (blast.cracks(distanceToDisc(flaw, center), std::min(flaw.radius, pieceSize * 0.5f))) giving.push_back(flaw);
  }
  for (const Flaw& flaw : giving) {
    Parts cut;
    for (geometry::Convex& part : rest) {
      Bounds bounds = boundsOf(part);
      if (!nearDisc(flaw, bounds.center, bounds.radius)) {
        cut.push_back(std::move(part));
        continue;
      }
      float offset = glm::dot(flaw.normal, flaw.center);
      for (const geometry::Plane& side : {geometry::Plane{flaw.normal, offset}, geometry::Plane{-flaw.normal, -offset}}) {
        if (auto half = geometry::clip(part, side); half && geometry::volume(*half) > kDust) cut.push_back(std::move(*half));
      }
    }
    rest = std::move(cut);
  }

  std::size_t firstLeft = breakup.groups.size();
  for (Parts& group : connectedGroups(std::move(rest), giving)) breakup.groups.push_back({std::move(group), false, {}});

  // A crack splits what's left only where it runs right through: if one group still reaches
  // across it, the rock holds there, and the flaw stays a flaw.
  std::vector<Flaw> kept;
  for (const Flaw& flaw : flaws) {
    if (std::ranges::find_if(giving, [&](const Flaw& g) { return g.center == flaw.center && g.normal == flaw.normal; }) == giving.end()) {
      kept.push_back(flaw);
    }
  }
  for (const Flaw& flaw : giving) {
    Breakup::Crack crack{flaw, 0.0f, {}, {}};
    bool across = false;
    for (std::size_t g = firstLeft; g < breakup.groups.size() && !across; ++g) {
      bool above = false;
      bool below = false;
      for (const geometry::Convex& part : breakup.groups[g].parts) {
        Bounds bounds = boundsOf(part);
        if (!nearDisc(flaw, bounds.center, bounds.radius)) continue;
        (sideOf(flaw, bounds.center) > 0.0f ? above : below) = true;
      }
      across = above && below;
      if (above && !below) crack.above.push_back(g);
      if (below && !above) crack.below.push_back(g);
    }
    if (across || crack.above.empty() || crack.below.empty()) {
      kept.push_back(flaw);
      continue;
    }
    // The energy let go is for the crack's area within the rock, which can be less than its disc.
    float spread = std::min(flaw.radius, pieceSize * 0.5f);
    crack.energy = blast.lockedEnergy * std::numbers::pi_v<float> * spread * spread;
    breakup.cracks.push_back(std::move(crack));
  }
  for (Breakup::Group& group : breakup.groups) group.flaws = flawsWithin(group.parts, kept);
  return breakup;
}

}  // namespace archipelago::asteroid
