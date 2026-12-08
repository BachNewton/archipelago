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

Bounds boundsOf(const geometry::Convex& convex) {
  glm::vec3 center(0.0f);
  for (glm::vec3 corner : convex.corners) center += corner;
  center /= static_cast<float>(std::max<std::size_t>(convex.corners.size(), 1));
  float radius = 0.0f;
  for (glm::vec3 corner : convex.corners) radius = std::max(radius, glm::length(corner - center));
  return {center, radius};
}

}  // namespace

std::vector<Parts> connectedGroups(Parts parts) {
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

std::optional<Breakup> breakUp(const Parts& parts, glm::vec3 hit, glm::vec3 normal, const BlastSettings& settings,
                               std::uint32_t seed) {
  if (sizeOf(parts) < settings.smallest) return std::nullopt;
  std::mt19937 random(seed);
  std::uniform_real_distribution<float> unit(0.0f, 1.0f);
  float radius = settings.radius;

  // The rock splits by which of a set of points it's closest to. Points close to the hit make the
  // fragments: many near it, fewer further away, and never so many that a fragment would come out
  // smaller than the smallest piece. Points in a ring further out keep the rest whole: what's
  // closest to them stays behind. Where the two meet is the crater's rough edge.
  float smallestVolume = settings.smallest * settings.smallest * settings.smallest;
  float zoneVolume = 4.0f / 3.0f * std::numbers::pi_v<float> * radius * radius * radius * 0.5f;
  int count = std::clamp(static_cast<int>(zoneVolume / (smallestVolume * 2.0f)), 2, std::max(settings.fragments, 2));
  glm::vec3 center = hit - normal * radius * 0.3f;
  std::vector<glm::vec3> seeds;
  for (int i = 0; i < count; ++i) seeds.push_back(center + randomDirection(random) * radius * 0.8f * std::pow(unit(random), 1.4f));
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
    seeds.push_back(center + direction * radius * (1.8f + 0.4f * unit(random)));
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
  float reach = radius * 1.2f;  // no fragment reaches further from the center than this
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
  for (Parts& cell : cells) {
    for (Parts& group : connectedGroups(std::move(cell))) breakup.groups.push_back({std::move(group), true});
  }
  if (breakup.groups.empty()) return std::nullopt;
  for (Parts& group : connectedGroups(std::move(rest))) breakup.groups.push_back({std::move(group), false});
  return breakup;
}

}  // namespace archipelago::asteroid
