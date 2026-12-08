// A long chain of dominoes, tipped over by pushing the first one, with the camera following the fall.

#include <archipelago/engine/island.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace archipelago::dominoes {
namespace {

using namespace input;

constexpr glm::vec3 kHalfExtents{0.06f, 0.45f, 0.22f};  // thin, tall and wide
constexpr int kCount = 1600;
constexpr int kOpeningCount = 160;  // in the spiral the chain starts from
constexpr float kSpacing = 0.55f;   // along the path, between dominoes
constexpr float kSpiralGrowth = 0.45f;  // how far a spiral widens per radian; its rings are 2.8 m apart
constexpr float kPi = 3.14159265f;

// A domino tipped further than this has started to fall; one tipped by kContactTilt has reached
// the next.
constexpr float kFallingTilt = 0.05f;  // radians
constexpr float kContactTilt = 0.5f;
// How many dominoes ahead of the front the follow looks for the next one falling, so one knocked
// aside doesn't stop it.
constexpr int kFrontReach = 6;

// One bend of the winding stretch: a loop of the given radius, turning left for positive degrees
// and right for negative ones.
struct Loop {
  float radius;
  float degrees;
};

// The winding stretch between the two spirals: it arcs around to the far one in loops, turning
// right a little more than left in two places to bend the way.
constexpr std::array kLoops{
    Loop{6, -200}, Loop{6, 200}, Loop{7, -220}, Loop{7, 220},
    Loop{7, -215}, Loop{7, 185}, Loop{6, -215}, Loop{6, 185}, Loop{7, -215}, Loop{7, 185},
    Loop{5, -200}, Loop{5, 200}, Loop{8, -190}, Loop{8, 190}, Loop{6, -220}, Loop{6, 220},
    Loop{7, -215}, Loop{7, 185}, Loop{6, -215}, Loop{6, 185}, Loop{7, -215}, Loop{7, 185},
    Loop{6, -200}, Loop{6, 200},
};

// Where a domino stands, on the ground, and the direction it faces, along the path.
struct Spot {
  glm::vec2 position;  // x and z
  float heading;       // radians from +x toward +z
};

// Spots along a spiral widening from the middle outwards, turning toward +z from +x.
std::vector<Spot> spiralOutwards(int count) {
  std::vector<Spot> spots;
  float theta = 4.0f;  // where the spiral starts: tighter, and dominoes don't fit
  for (int i = 0; i < count; ++i) {
    float radius = kSpiralGrowth * theta;
    glm::vec2 tangent(kSpiralGrowth * std::cos(theta) - radius * std::sin(theta),
                      kSpiralGrowth * std::sin(theta) + radius * std::cos(theta));
    spots.push_back({{radius * std::cos(theta), radius * std::sin(theta)}, std::atan2(tangent.y, tangent.x)});
    theta += kSpacing / std::sqrt(radius * radius + kSpiralGrowth * kSpiralGrowth);
  }
  return spots;
}

// How sharply a spiral bends where it's this far from its middle.
float spiralCurvature(float radius) {
  float b2 = kSpiralGrowth * kSpiralGrowth;
  return (radius * radius + 2.0f * b2) / std::pow(radius * radius + b2, 1.5f);
}

// Walks a path from a spot, laying a spot every kSpacing meters. Each stretch eases the bend from
// what it was to what it asks for, so the path has no corners.
class Walker {
 public:
  Walker(Spot from, float curvature) : position_(from.position), heading_(from.heading), curvature_(curvature) {}

  // Walks `length` meters, easing the bend to `curvature` (1 / radius, positive turning left).
  void walk(float length, float curvature, std::vector<Spot>& spots) {
    constexpr double kStep = 0.005;
    int steps = std::max(1, static_cast<int>(length / kStep));
    double step = static_cast<double>(length) / steps;
    double from = curvature_;
    for (int i = 0; i < steps; ++i) {
      heading_ += (from + (curvature - from) * (i + 0.5) / steps) * step;
      position_ += step * glm::dvec2(std::cos(heading_), std::sin(heading_));
      walked_ += step;
      if (walked_ >= kSpacing) {
        walked_ -= kSpacing;
        spots.push_back({glm::vec2(position_), static_cast<float>(heading_)});
      }
    }
    curvature_ = curvature;
  }

 private:
  glm::dvec2 position_;
  double heading_;
  double curvature_;
  double walked_ = 0.0;
};

// The whole chain: a spiral out from its middle, a winding stretch, and a wider spiral in to the
// middle of another, centered on the world.
std::vector<Spot> layOut() {
  std::vector<Spot> spots = spiralOutwards(kOpeningCount);

  // Leave the spiral along its last turn, straighten out, and wind away.
  Spot last = spots.back();
  float lastRadius = glm::length(last.position);
  Walker walker(last, spiralCurvature(lastRadius));
  walker.walk(8.0f, 0.0f, spots);
  walker.walk(14.0f, 0.0f, spots);
  for (Loop loop : kLoops) {
    float curvature = (loop.degrees > 0.0f ? 1.0f : -1.0f) / loop.radius;
    float length = loop.radius * std::abs(loop.degrees) * kPi / 180.0f;
    walker.walk(3.0f, curvature, spots);  // easing into the loop takes its first 3 meters
    walker.walk(length - 3.0f, curvature, spots);
  }

  // The chain ends in a spiral like the opening one, wider and walked inwards, so turning right,
  // which the approach eases into. The approach's length alone sets how many dominoes it takes,
  // so counting them first leaves the spiral the rest.
  constexpr std::array kApproach{15.0f, 10.0f, 10.0f};
  std::vector<Spot> counted;
  Walker counter = walker;
  for (float length : kApproach) counter.walk(length, 0.0f, counted);
  std::vector<Spot> finale = spiralOutwards(kCount - static_cast<int>(spots.size() + counted.size()));
  std::reverse(finale.begin(), finale.end());
  walker.walk(kApproach[0], 0.0f, spots);
  walker.walk(kApproach[1], 0.0f, spots);
  walker.walk(kApproach[2], -spiralCurvature(glm::length(finale.front().position)), spots);

  // Turn the spiral around and place it to carry on from the end of the approach.
  Spot end = spots.back();
  glm::vec2 forward(std::cos(end.heading), std::sin(end.heading));
  glm::vec2 start = end.position + forward * kSpacing;
  float turn = end.heading - (finale.front().heading + kPi);
  glm::vec2 origin = finale.front().position;
  float c = std::cos(turn), s = std::sin(turn);
  for (const Spot& spot : finale) {
    glm::vec2 d = spot.position - origin;
    spots.push_back({start + glm::vec2(c * d.x - s * d.y, s * d.x + c * d.y), spot.heading + kPi + turn});
  }

  // Center the chain on the world.
  glm::vec2 low(1e9f), high(-1e9f);
  for (const Spot& spot : spots) {
    low = glm::min(low, spot.position);
    high = glm::max(high, spot.position);
  }
  glm::vec2 middle = (low + high) * 0.5f;
  for (Spot& spot : spots) spot.position -= middle;
  return spots;
}

// The tilt of a body from upright, in radians.
float tilt(const physics::Pose& pose) {
  float up = (pose.rotation * glm::vec3(0.0f, 1.0f, 0.0f)).y;
  return std::acos(std::clamp(up, -1.0f, 1.0f));
}

// Eases a point toward a moving target without overshooting, its speed changing smoothly, so the
// camera never jerks however the target moves. `seconds` is about how far behind it trails.
glm::vec3 smoothFollow(glm::vec3 current, glm::vec3 target, glm::vec3& velocity, float seconds, float dt) {
  float omega = 2.0f / std::max(seconds, 0.01f);
  float x = omega * dt;
  float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
  glm::vec3 change = current - target;
  glm::vec3 pulled = (velocity + omega * change) * dt;
  velocity = (velocity - omega * pulled) * decay;
  return target + (change + pulled) * decay;
}

struct Domino {
  physics::Body body;
  glm::vec3 color;
};

class Dominoes final : public Island {
 public:
  void start(IslandContext& context) override {
    Tuning& tuning = context.tuning();
    tuning.bind("dominoes.push", push_);
    tuning.bind("dominoes.push_at_start", pushAtStart_);
    tuning.bind("camera.spin_speed", spinSpeed_);
    tuning.bind("camera.follow_seconds", followSeconds_);
    tuning.bind("camera.lead", lead_);
    tuning.bind("camera.mouse_turn", mouseTurn_);
    tuning.bind("camera.key_turn_speed", keyTurnSpeed_);
    tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
    tuning.bind("camera.zoom_speed", zoomSpeed_);

    Input& input = context.input();
    pushButton_ = input.addButton("push", {Key::Space, MouseButton::Left, ControllerButton::South});
    reset_ = input.addButton("reset", {Key::R, ControllerButton::North});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    // Circling the camera around the falling front: the mouse while the right button is held, WASD
    // or the arrow keys, or either stick. Each has its own speed in tuning, so the actions are
    // bound at a rate of 1 and scaled in update().
    orbitMouse_ = input.addAxis2D("orbit_mouse", {MouseMotion{1.0f, MouseButton::Right}});
    orbitKeys_ = input.addAxis2D("orbit_keys", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f},
                                                KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}});
    orbitStick_ = input.addAxis2D("orbit_stick", {Stick{ControllerStick::Right, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
    // Positive zooms out.
    zoom_ = input.addAxis("zoom", {MouseWheel{-1.0f}, KeyPair{Key::E, Key::Q, 4.0f},
                                   TriggerPair{ControllerTrigger::Right, ControllerTrigger::Left, 4.0f}});

    context.debug().button("Set the dominoes up again", [this] { resetRequested_ = true; });
    spots_ = layOut();
    build(context.physics());
    focus_ = frontPoint();
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    physics::World& world = context.physics();
    if (input.pressed(reset_) || resetRequested_) {
      resetRequested_ = false;
      for (const Domino& domino : dominoes_) world.remove(domino.body);
      world.remove(floor_);
      dominoes_.clear();
      build(world);
    }
    if ((input.pressed(pushButton_) || pushAtStart_) && !pushed_) {
      pushed_ = true;
      // Topple the first domino by replacing it with one already falling forward.
      physics::Pose first = world.pose(dominoes_.front().body);
      world.remove(dominoes_.front().body);
      glm::vec3 forward = first.rotation * glm::vec3(1.0f, 0.0f, 0.0f);
      dominoes_.front().body = world.addBox({.halfExtents = kHalfExtents,
                                             .position = first.position,
                                             .rotation = first.rotation,
                                             .linearVelocity = forward * push_,
                                             .angularVelocity = glm::cross(glm::vec3(0, 1, 0), forward) * push_ * 2.0f});
    }
    if (pushed_) trackFront(world);
    focus_ = smoothFollow(focus_, frontPoint(), focusVelocity_, followSeconds_, seconds);

    // The mouse reports pixels moved; keys and sticks report how long they've been held, this frame.
    glm::vec2 turn = input.value(orbitMouse_) * mouseTurn_ + input.value(orbitKeys_) * keyTurnSpeed_ +
                     input.value(orbitStick_) * stickTurnSpeed_;
    // The camera circles the front, so looking right moves it left and looking up moves it down.
    yaw_ += spinSpeed_ * seconds - turn.x;
    pitch_ = std::clamp(pitch_ - turn.y, 0.08f, 1.5f);
    distance_ = std::clamp(distance_ * std::exp(input.value(zoom_) * zoomSpeed_ * 0.1f), 4.0f, 160.0f);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    scene.camera.target = focus_;
    scene.camera.position = focus_ + distance_ * glm::vec3(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_),
                                                           std::cos(yaw_) * std::cos(pitch_));
    // Zoomed out over the whole chain, the haze and the view reach further.
    scene.camera.farPlane = 300.0f + distance_;
    scene.hazeStart = 40.0f + distance_;
    scene.boxes.reserve(dominoes_.size() + 1);
    scene.boxes.push_back({glm::translate(glm::mat4(1.0f), {0.0f, -0.5f, 0.0f}) * glm::scale(glm::mat4(1.0f), {1000.0f, 1.0f, 1000.0f}),
                           {0.30f, 0.36f, 0.42f}, render::Surface::Checkered});
    for (const Domino& domino : dominoes_) {
      physics::Pose pose = context.physics().pose(domino.body);
      scene.boxes.push_back({glm::translate(glm::mat4(1.0f), pose.position) * glm::mat4_cast(pose.rotation) *
                                 glm::scale(glm::mat4(1.0f), kHalfExtents * 2.0f),
                             domino.color});
    }
  }

 private:
  void build(physics::World& world) {
    pushed_ = false;
    front_ = 0;
    progress_ = 0.0f;
    floor_ = world.addBox({.halfExtents = {500.0f, 0.5f, 500.0f}, .position = {0.0f, -0.5f, 0.0f}, .motion = physics::Motion::Static});
    for (std::size_t i = 0; i < spots_.size(); ++i) {
      const Spot& spot = spots_[i];
      glm::vec3 position(spot.position.x, kHalfExtents.y, spot.position.y);
      glm::quat rotation = glm::angleAxis(-spot.heading, glm::vec3(0, 1, 0));  // its face toward the next
      // A rainbow every kOpeningCount dominoes, so the colors change wherever the camera is.
      float hue = static_cast<float>(i % kOpeningCount) / kOpeningCount;
      glm::vec3 color(0.5f + 0.45f * std::cos(6.28f * hue), 0.5f + 0.45f * std::cos(6.28f * (hue - 0.33f)),
                      0.5f + 0.45f * std::cos(6.28f * (hue - 0.67f)));
      dominoes_.push_back({world.addBox({.halfExtents = kHalfExtents, .position = position, .rotation = rotation}), color * color});
    }
  }

  // Moves the front on to the furthest domino falling just ahead of it, and measures how far
  // along the chain the fall has got, in dominoes: the front's index and how far it has tipped
  // toward the next. It never goes back, so the camera never does.
  void trackFront(physics::World& world) {
    int last = static_cast<int>(dominoes_.size()) - 1;
    for (int i = std::min(front_ + kFrontReach, last); i > front_; --i) {
      if (tilt(world.simulatedPose(dominoes_[i].body)) > kFallingTilt) {
        front_ = i;
        break;
      }
    }
    float tipped = std::clamp(tilt(world.simulatedPose(dominoes_[front_].body)) / kContactTilt, 0.0f, 1.0f);
    progress_ = std::max(progress_, static_cast<float>(front_) + tipped);
  }

  // The point the camera aims for: on the path, a little ahead of the front.
  glm::vec3 frontPoint() const {
    float along = std::clamp(progress_ + lead_ / kSpacing, 0.0f, static_cast<float>(spots_.size() - 1));
    std::size_t i = static_cast<std::size_t>(along);
    std::size_t next = std::min(i + 1, spots_.size() - 1);
    glm::vec2 at = glm::mix(spots_[i].position, spots_[next].position, along - static_cast<float>(i));
    return {at.x, kHalfExtents.y, at.y};
  }

  float push_ = 1.2f;
  bool pushAtStart_ = false;
  float spinSpeed_ = 0.05f;
  float followSeconds_ = 0.8f;
  float lead_ = 1.5f;
  float mouseTurn_ = 0.005f;
  float keyTurnSpeed_ = 1.8f;
  float stickTurnSpeed_ = 2.4f;
  float zoomSpeed_ = 1.0f;
  ButtonAction pushButton_{}, reset_{}, quit_{};
  AxisAction zoom_{};
  Axis2DAction orbitMouse_{}, orbitKeys_{}, orbitStick_{};
  std::vector<Spot> spots_;
  physics::Body floor_{};
  std::vector<Domino> dominoes_;
  bool pushed_ = false;
  bool resetRequested_ = false;
  int front_ = 0;
  float progress_ = 0.0f;
  glm::vec3 focus_{0.0f};
  glm::vec3 focusVelocity_{0.0f};
  float yaw_ = 0.0f;
  float pitch_ = 0.6f;
  float distance_ = 18.0f;
};

}  // namespace
}  // namespace archipelago::dominoes

ARCHIPELAGO_ISLAND(dominoes, "Dominoes", Demo, archipelago::dominoes::Dominoes)
