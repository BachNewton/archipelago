#include "markers.hpp"

#include "coast.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdint>
#include <numbers>

namespace archipelago::waterlab {
namespace {

// Paint, in linear RGB.
constexpr glm::vec3 kRed{0.45f, 0.015f, 0.01f};
constexpr glm::vec3 kGreen{0.015f, 0.2f, 0.04f};
constexpr glm::vec3 kYellow{0.75f, 0.5f, 0.0f};
constexpr glm::vec3 kBlack{0.015f, 0.015f, 0.015f};
constexpr glm::vec3 kWhite{0.7f, 0.7f, 0.7f};

constexpr int kAround = 24;
constexpr float kPole = 0.15f;  // a spar's radius
constexpr float kFoot = -4.0f;  // how far under the water a spar reaches

class Builder {
 public:
  explicit Builder(render::Mesh& mesh) : mesh_(mesh) {}

  void at(glm::vec3 position) { origin_ = position; }

  // A band of a round post, from height y0 to y1, closed at both ends.
  void cylinder(float radius, float y0, float y1, glm::vec3 color) {
    ring(radius, y0, y1, color);
    disc(radius, y0, color, -1.0f);
    disc(radius, y1, color, 1.0f);
  }

  // A cone with its base at `base` and its point at `apex`, above or below.
  void cone(float radius, float base, float apex, glm::vec3 color) {
    float sign = apex > base ? 1.0f : -1.0f;
    float slant = std::atan2(radius, std::abs(apex - base));
    auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
    for (int i = 0; i <= kAround; ++i) {
      glm::vec2 around = direction(i);
      glm::vec3 normal = glm::normalize(glm::vec3(around.x * std::cos(slant), sign * std::sin(slant), around.y * std::cos(slant)));
      add({around.x * radius, base, around.y * radius}, normal, color);
      add({0.0f, apex, 0.0f}, normal, color);
    }
    for (int i = 0; i < kAround; ++i) {
      std::uint32_t b0 = first + 2 * i, a0 = b0 + 1, b1 = b0 + 2;
      triangle(b0, a0, b1, sign > 0.0f);
    }
    disc(radius, base, color, -sign);
  }

  // A ball, from below its middle to above.
  void ball(float radius, float middle, glm::vec3 color) {
    constexpr int kRings = 12;
    auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
    for (int r = 0; r <= kRings; ++r) {
      float polar = std::numbers::pi_v<float> * static_cast<float>(r) / kRings;
      for (int i = 0; i <= kAround; ++i) {
        glm::vec2 around = direction(i);
        glm::vec3 normal(std::sin(polar) * around.x, std::cos(polar), std::sin(polar) * around.y);
        add(normal * radius + glm::vec3(0.0f, middle, 0.0f), normal, color);
      }
    }
    for (int r = 0; r < kRings; ++r) {
      for (int i = 0; i < kAround; ++i) {
        std::uint32_t a = first + r * (kAround + 1) + i, b = a + kAround + 1;
        triangle(a, b, b + 1, false);
        triangle(a, b + 1, a + 1, false);
      }
    }
  }

 private:
  static glm::vec2 direction(int i) {
    float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kAround;
    return {std::cos(angle), std::sin(angle)};
  }

  void add(glm::vec3 position, glm::vec3 normal, glm::vec3 color) {
    mesh_.vertices.push_back({origin_ + position, normal});
    glm::vec3 c = glm::clamp(color, 0.0f, 1.0f) * 255.0f + 0.5f;
    mesh_.colors.push_back({static_cast<std::uint8_t>(c.r), static_cast<std::uint8_t>(c.g), static_cast<std::uint8_t>(c.b), 255});
  }

  // Counter-clockwise seen from outside: `outward` says the points as given go that way round.
  void triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c, bool outward) {
    if (outward) {
      mesh_.indices.insert(mesh_.indices.end(), {a, b, c});
    } else {
      mesh_.indices.insert(mesh_.indices.end(), {a, c, b});
    }
  }

  void ring(float radius, float y0, float y1, glm::vec3 color) {
    auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
    for (int i = 0; i <= kAround; ++i) {
      glm::vec2 around = direction(i);
      glm::vec3 normal(around.x, 0.0f, around.y);
      add({around.x * radius, y0, around.y * radius}, normal, color);
      add({around.x * radius, y1, around.y * radius}, normal, color);
    }
    for (int i = 0; i < kAround; ++i) {
      std::uint32_t a = first + 2 * i, b = a + 1, c = a + 2, d = a + 3;
      triangle(a, b, d, true);
      triangle(a, d, c, true);
    }
  }

  // A flat end, facing up (`facing` 1) or down (-1).
  void disc(float radius, float y, glm::vec3 color, float facing) {
    auto middle = static_cast<std::uint32_t>(mesh_.vertices.size());
    glm::vec3 normal(0.0f, facing, 0.0f);
    add({0.0f, y, 0.0f}, normal, color);
    for (int i = 0; i <= kAround; ++i) {
      glm::vec2 around = direction(i);
      add({around.x * radius, y, around.y * radius}, normal, color);
    }
    for (int i = 0; i < kAround; ++i) triangle(middle, middle + 1 + i, middle + 2 + i, facing < 0.0f);
  }

  render::Mesh& mesh_;
  glm::vec3 origin_{0.0f};
};

// A spar painted in bands, from its foot under the water to `top`: each band's color up to its
// height, the last to the top.
struct Band {
  float upTo;
  glm::vec3 color;
};
void spar(Builder& build, std::initializer_list<Band> bands) {
  float from = kFoot;
  for (const Band& band : bands) {
    build.cylinder(kPole, from, band.upTo, band.color);
    from = band.upTo;
  }
}

// The cardinal marks' double cones: `lower` and `upper` point up (true) or down (false).
void cones(Builder& build, bool lower, bool upper) {
  constexpr float kRadius = 0.26f, kHeight = 0.4f, kLow = 2.45f, kHigh = 2.95f;
  build.cylinder(0.035f, 2.2f, kHigh + kHeight, kBlack);
  build.cone(kRadius, lower ? kLow : kLow + kHeight, lower ? kLow + kHeight : kLow, kBlack);
  build.cone(kRadius, upper ? kHigh : kHigh + kHeight, upper ? kHigh + kHeight : kHigh, kBlack);
}

// A tide gauge: a white post marked in black every 10 cm, thicker every half meter and meter,
// with a red line at the calm water's level, from under the seabed to 3 m above the water.
void gauge(Builder& build) {
  constexpr float kRadius = 0.09f;
  float from = -12.0f;
  for (int step = -30; step <= 30; ++step) {
    float line = static_cast<float>(step) * 0.1f;
    float width = step % 10 == 0 ? 0.1f : step % 5 == 0 ? 0.05f : 0.02f;
    build.cylinder(kRadius, from, line - width * 0.5f, kWhite);
    build.cylinder(kRadius, line - width * 0.5f, line + width * 0.5f, step == 0 ? kRed : kBlack);
    from = line + width * 0.5f;
  }
  build.cylinder(kRadius, from, 3.2f, kWhite);
}

// A scale pole: red and white by the meter, from the calm water's level to 5 m above it, and white
// below, to under the seabed.
void scalePole(Builder& build) {
  constexpr float kRadius = 0.12f;
  build.cylinder(kRadius, -40.0f, 0.0f, kWhite);
  for (int meter = 0; meter < 5; ++meter) {
    build.cylinder(kRadius, static_cast<float>(meter), static_cast<float>(meter + 1), meter % 2 == 0 ? kRed : kWhite);
  }
}

// A person, 1.8 m tall, their feet at height `y`: legs, a body and a head.
void person(Builder& build, float y) {
  build.cylinder(0.14f, y, y + 0.85f, kBlack);
  build.cylinder(0.21f, y + 0.85f, y + 1.5f, kYellow);
  build.ball(0.15f, y + 1.65f, kWhite);
}

}  // namespace

Markers makeMarkers() {
  auto mesh = std::make_shared<render::Mesh>();
  Builder build(*mesh);
  Markers markers;

  // A channel's gate out in deep water in front of the shelf: red to port, green to starboard.
  build.at({35.0f, 0.0f, -42.0f});
  spar(build, {{2.2f, kRed}});
  build.cylinder(0.22f, 2.35f, 2.85f, kRed);
  build.cylinder(0.035f, 2.2f, 2.35f, kRed);
  build.at({65.0f, 0.0f, -42.0f});
  spar(build, {{2.2f, kGreen}});
  build.cylinder(0.035f, 2.2f, 2.4f, kGreen);
  build.cone(0.26f, 2.4f, 2.95f, kGreen);

  // The cardinal marks, each on a different shore: north at the shelf's drop-off, south at the foot
  // of the rock face, west off the rock slab, east far out from the gentle slope.
  build.at({50.0f, 0.0f, -21.0f});
  spar(build, {{0.9f, kYellow}, {2.2f, kBlack}});
  cones(build, true, true);
  build.at({-8.0f, 0.0f, -6.0f});
  spar(build, {{0.9f, kBlack}, {2.2f, kYellow}});
  cones(build, false, false);
  build.at({-60.0f, 0.0f, -14.0f});
  spar(build, {{0.7f, kYellow}, {1.5f, kBlack}, {2.2f, kYellow}});
  cones(build, true, false);
  build.at({-90.0f, 0.0f, -70.0f});
  spar(build, {{0.7f, kBlack}, {1.5f, kYellow}, {2.2f, kBlack}});
  cones(build, false, true);

  // A round yellow buoy just past the boulders, a mast on it and an X on top.
  glm::vec3 buoy(108.0f, 0.0f, -20.0f);
  build.at(buoy);
  build.ball(0.75f, 0.15f, kYellow);
  build.cylinder(0.05f, 0.8f, 2.2f, kYellow);
  for (float turn : {0.785f, -0.785f}) {
    glm::mat4 transform = glm::translate(glm::mat4(1.0f), buoy + glm::vec3(0.0f, 2.5f, 0.0f));
    transform = glm::rotate(transform, turn, glm::vec3(0.0f, 0.0f, 1.0f));
    markers.boxes.push_back({glm::scale(transform, glm::vec3(0.07f, 0.6f, 0.07f)), kYellow});
  }

  // A gauge in the foreground of each shore's view, a little right of the middle, in the water.
  for (const Coast::Shore& shore : Coast::kShores) {
    build.at({shore.x + 7.0f, 0.0f, -13.0f});
    gauge(build);
  }

  markers.mesh = mesh;

  // For scale out at sea: poles 10 m apart, in a row straight out from the rock face and another
  // across it, and by where they cross a person on a platform 3 m up, clear of most waves.
  auto scale = std::make_shared<render::Mesh>();
  Builder measure(*scale);
  for (int i = 3; i <= 10; ++i) {
    measure.at({0.0f, 0.0f, -10.0f * static_cast<float>(i)});
    scalePole(measure);
  }
  for (int i = -5; i <= 2; ++i) {
    if (i == 0) continue;
    measure.at({10.0f * static_cast<float>(i), 0.0f, -50.0f});
    scalePole(measure);
  }
  measure.at({-5.0f, 0.0f, -45.0f});
  measure.cylinder(0.12f, -40.0f, 2.9f, kWhite);
  measure.cylinder(0.8f, 2.9f, 3.0f, kWhite);
  person(measure, 3.0f);
  markers.scale = scale;
  return markers;
}

Boat makeBoat() {
  Boat boat;
  auto mesh = std::make_shared<render::Mesh>();
  Builder build(*mesh);
  build.cylinder(0.5f, 0.0f, 1.0f, kWhite);
  boat.tube = mesh;
  constexpr float kLong = 14.0f, kSide = 2.5f, kTop = 1.0f;
  const glm::mat4 one(1.0f);
  // A tube this thick from one point along the boat or up.
  auto up = [&](glm::vec3 foot, float height, float thick) {
    boat.tubes.push_back(glm::scale(glm::translate(one, foot), glm::vec3(thick, height, thick)));
  };
  auto along = [&](float y, float z, float thick) {
    glm::mat4 lying = glm::rotate(glm::translate(one, glm::vec3(kLong * 0.5f, y, z)), std::numbers::pi_v<float> * 0.5f, glm::vec3(0.0f, 0.0f, 1.0f));
    boat.tubes.push_back(glm::scale(lying, glm::vec3(thick, kLong, thick)));
  };
  for (float side : {-kSide, kSide}) {
    along(Boat::kDeck + kTop, side, 0.05f);
    along(Boat::kDeck + kTop * 0.66f, side, 0.025f);
    along(Boat::kDeck + kTop * 0.33f, side, 0.025f);
    // The posts stand clear of the middle, where one looks out.
    for (float x = -6.3f; x < kLong * 0.5f; x += 1.8f) up({x, Boat::kDeck, side}, kTop, 0.038f);
    boat.boxes.push_back({glm::scale(glm::translate(one, glm::vec3(0.0f, Boat::kDeck + 0.04f, side)), glm::vec3(kLong, 0.12f, 0.08f)), kWhite});
  }
  boat.boxes.push_back({glm::scale(glm::translate(one, glm::vec3(0.0f, Boat::kDeck - 0.1f, 0.0f)), glm::vec3(kLong, 0.2f, kSide * 2.0f)), glm::vec3(0.16f, 0.17f, 0.17f)});
  return boat;
}

}  // namespace archipelago::waterlab
