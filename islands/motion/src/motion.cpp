// A character made with Adobe Mixamo to move around a floor: WASD or the left stick walks him and
// Shift or a full push of the stick runs him, the camera following. He faces the way he goes, or,
// while the right mouse button or LB is held, the way the camera looks, stepping sideways and
// backward to move, and stepping round on the spot when it looks well away. Space or A jumps: the island decides his arc and keeps his speed, the takeoff
// tucks his legs, a mid-air loop holds them, and the landing reaches for the floor as he nears it.
// Standing, walking and running in every direction blend into each other by his speed and heading,
// their steps kept together. A panel says what the model holds and what he's
// doing. Its files arrive with the island's downloads.

#include <archipelago/animation/animation.hpp>
#include <archipelago/assets/model_file.hpp>
#include <archipelago/engine/island.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <tuple>
#include <cmath>
#include <format>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace archipelago::motion {
namespace {

using namespace input;

constexpr const char* kCharacter = "Exo Gray.fbx";
constexpr const char* kIdle = "animations/idle.fbx";
constexpr const char* kWalk = "animations/walking.fbx";
constexpr const char* kRun = "animations/standard run.fbx";
constexpr const char* kWalkLeft = "animations/left strafe walking.fbx";
constexpr const char* kWalkRight = "animations/right strafe walking.fbx";
constexpr const char* kRunLeft = "animations/left strafe.fbx";
constexpr const char* kRunRight = "animations/right strafe.fbx";
constexpr const char* kWalkBack = "animations/walking backward.fbx";
constexpr const char* kRunBack = "animations/running backward.fbx";
constexpr const char* kTurnLeft = "animations/left turn 90.fbx";
constexpr const char* kTurnRight = "animations/right turn 90.fbx";
constexpr const char* kJumpUp = "animations/jumping up.fbx";
constexpr const char* kFalling = "animations/falling idle.fbx";
constexpr const char* kLanding = "animations/falling to landing.fbx";

constexpr const char* kPanel = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; pointer-events: none; }
#panel { position: absolute; left: 16dp; top: 16dp; padding: 10dp 14dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-weight: bold; margin-bottom: 6dp; }
#details { color: #a9b6c4; margin-bottom: 8dp; }
#doing { font-weight: bold; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #5b6673; }
</style>
</head>
<body>
<div id="panel"><div id="title">Exo Gray</div><div id="details"></div><div id="doing"></div></div>
<div id="hint"></div>
</body>
</rml>
)";

constexpr char kKeyboardHint[] =
    "WASD to move · Shift to run · Space to jump · Hold the right mouse button to turn the camera and face its way · "
    "Arrow keys to turn the camera · Wheel to zoom · Esc to leave";
constexpr char kControllerHint[] =
    "Left stick to move, further to run · A to jump · Right stick to turn the camera · Hold LB to face its way · Triggers to zoom · "
    "Back to leave";

// A count with its thousands apart: 33,632.
std::string count(std::size_t value) {
  std::string digits = std::to_string(value);
  for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
  return digits;
}

// Eases a share from 0 to 1, so blends start and finish gently.
float eased(float share) {
  share = std::clamp(share, 0.0f, 1.0f);
  return share * share * (3.0f - 2.0f * share);
}

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

// The angle from `from` to `to` the short way round, in radians.
float turnBetween(float from, float to) { return std::remainder(to - from, kTurn); }

// An angle brought into [0, a whole turn).
float around(float angle) {
  float wrapped = std::fmod(angle, kTurn);
  return wrapped < 0.0f ? wrapped + kTurn : wrapped;
}

// One of a gait's animations, the way it carries him (its angle from straight ahead, +z, toward his
// left, +x) and how fast.
struct Heading {
  const animation::Clip* clip;
  float angle;
  float speed;

  explicit Heading(const animation::Clip& of)
      : clip(&of), angle(around(std::atan2(of.travel.x, of.travel.z))), speed(glm::length(of.travel)) {}
};

// Walking or running in every direction, from its animations going four ways: ahead, left, back
// and right. People go slower backward than forward, so each has its own speed.
struct Gait {
  std::array<Heading, 4> headings;

  Gait(const animation::Clip& ahead, const animation::Clip& left, const animation::Clip& back, const animation::Clip& right)
      : headings{Heading(ahead), Heading(left), Heading(back), Heading(right)} {}

  // The heading nearest `angle`.
  std::size_t nearest(float angle) const {
    std::size_t best = 0;
    for (std::size_t i = 1; i < headings.size(); ++i) {
      if (std::abs(turnBetween(angle, headings[i].angle)) < std::abs(turnBetween(angle, headings[best].angle))) best = i;
    }
    return best;
  }
};

class Motion final : public Island {
 public:
  void start(IslandContext& context) override {
    Tuning& tuning = context.tuning();
    tuning.bind("camera.turn_speed", turnSpeed_);
    tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
    tuning.bind("camera.mouse_turn", mouseTurn_);
    tuning.bind("camera.zoom_speed", zoomSpeed_);
    tuning.bind("movement.acceleration", acceleration_);
    tuning.bind("movement.turn_speed", facingTurnSpeed_);
    tuning.bind("jump.height", jumpHeight_);
    tuning.bind("jump.gravity", gravity_);
    tuning.bind("jump.air_control", airControl_);

    Input& input = context.input();
    move_ = input.addAxis2D("move", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
    run_ = input.addButton("run", {Key::LeftShift});
    aim_ = input.addButton("aim", {MouseButton::Right, ControllerButton::LeftShoulder});
    jump_ = input.addButton("jump", {Key::Space, ControllerButton::South});
    lookMouse_ = input.addAxis2D("look_mouse", {MouseMotion{1.0f, MouseButton::Right}});
    lookKeys_ = input.addAxis2D("look_keys", {KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}});
    lookStick_ = input.addAxis2D("look_stick", {Stick{ControllerStick::Right, 1.0f}});
    zoom_ = input.addAxis("zoom", {MouseWheel{-0.1f}, KeyPair{Key::E, Key::Q, 1.0f},
                                   TriggerPair{ControllerTrigger::Right, ControllerTrigger::Left, 1.0f}});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});

    model_ = assets::loadModel(context.cargo().path(kCharacter));
    idleClip_ = assets::loadClip(context.cargo().path(kIdle), model_.skeleton);
    walkClip_ = assets::loadClip(context.cargo().path(kWalk), model_.skeleton);
    runClip_ = assets::loadClip(context.cargo().path(kRun), model_.skeleton);
    for (auto [clip, file] : {std::pair(&walkLeftClip_, kWalkLeft), std::pair(&walkRightClip_, kWalkRight),
                              std::pair(&walkBackClip_, kWalkBack), std::pair(&runLeftClip_, kRunLeft),
                              std::pair(&runRightClip_, kRunRight), std::pair(&runBackClip_, kRunBack),
                              std::pair(&turnLeftClip_, kTurnLeft), std::pair(&turnRightClip_, kTurnRight)}) {
      *clip = assets::loadClip(context.cargo().path(file), model_.skeleton);
    }
    jumpUpClip_ = assets::loadClip(context.cargo().path(kJumpUp), model_.skeleton);
    fallingClip_ = assets::loadClip(context.cargo().path(kFalling), model_.skeleton);
    landingClip_ = assets::loadClip(context.cargo().path(kLanding), model_.skeleton);
    learnLanding();
    walking_.emplace(walkClip_, walkLeftClip_, walkBackClip_, walkRightClip_);
    running_.emplace(runClip_, runLeftClip_, runBackClip_, runRightClip_);
    for (std::size_t i = 0; i < walking_->headings.size(); ++i) {
      if (walking_->headings[i].speed <= 0.0f || running_->headings[i].speed <= walking_->headings[i].speed) {
        throw std::runtime_error("Motion's walks cover no ground, or a run covers less than its walk");
      }
    }
    if (turnLeftClip_.turn * turnRightClip_.turn >= 0.0f) throw std::runtime_error("Motion's turns on the spot don't turn opposite ways");
    spine_ = model_.skeleton.find("mixamorig:Spine");
    if (spine_ >= 0 && model_.skeleton.bones[static_cast<std::size_t>(spine_)].parent != model_.skeleton.root) spine_ = -1;
    pose_ = idleClip_.sample(0.0f);

    panel_ = &context.ui().load(kPanel);
    panel_->setText("details", std::format("{} triangles, {} bones, {} pictures", count(model_.triangles), count(model_.bones),
                                           count(model_.textures)));
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    bool controller = input.lastDevice() == Device::Controller;
    panel_->setText("hint", controller ? kControllerHint : kKeyboardHint);
    turnCamera(input);
    if (seconds <= 0.0f) return;

    // Where he's asked to go, relative to the camera, and how fast: a keyboard walks him, or runs
    // him with Shift; a stick walks him at a light push and runs him at a full one.
    glm::vec2 asked = input.value(move_) / seconds;
    float push = std::min(1.0f, glm::length(asked));
    glm::vec3 ahead(-std::sin(yaw_), 0.0f, -std::cos(yaw_));
    glm::vec3 right(std::cos(yaw_), 0.0f, -std::sin(yaw_));
    glm::vec3 direction = push > 0.0f ? glm::normalize(ahead * asked.y + right * asked.x) : glm::vec3(0.0f);
    // His top speed depends on the way he'd be going relative to his facing: slower backward. He
    // faces his way unless aiming, so then it's straight ahead.
    bool aiming = input.held(aim_);
    float asking = 0.0f;
    if (aiming && push > 0.0f) {
      asking = std::atan2(glm::dot(direction, glm::vec3(std::cos(facing_), 0.0f, -std::sin(facing_))),
                          glm::dot(direction, glm::vec3(std::sin(facing_), 0.0f, std::cos(facing_))));
    }
    chooseWay(asking);
    const Gait& gait = controller || input.held(run_) ? *running_ : *walking_;
    glm::vec3 wanted = direction * (push * speedOf(gait));
    if (input.pressed(jump_) && !airborne_) {
      airborne_ = true;
      climb_ = std::sqrt(2.0f * gravity_ * jumpHeight_);
      airTime_ = 0.0f;
      landedFor_ = -1.0f;
    }

    // He speeds up, slows down and changes direction at a steady rate, and turns to face his way,
    // or the camera's while aiming.
    glm::vec3 change = wanted - velocity_;
    float step = acceleration_ * (airborne_ ? airControl_ : 1.0f) * seconds;
    velocity_ = glm::length(change) <= step ? wanted : velocity_ + glm::normalize(change) * step;
    position_ += velocity_ * seconds;
    if (airborne_) {
      airTime_ += seconds;
      climb_ -= gravity_ * seconds;
      height_ += climb_ * seconds;
      if (height_ <= 0.0f) {
        height_ = 0.0f;
        airborne_ = false;
        landedFor_ = 0.0f;
      }
    } else if (landedFor_ >= 0.0f) {
      landedFor_ += seconds;
    }
    float speed = glm::length(velocity_);
    turnHim(aiming, std::atan2(ahead.x, ahead.z), speed, seconds);
    // The way he's going, from straight ahead toward his left.
    glm::vec3 forward(std::sin(facing_), 0.0f, std::cos(facing_));
    glm::vec3 left(std::cos(facing_), 0.0f, -std::sin(facing_));
    float heading = speed > 0.05f ? std::atan2(glm::dot(velocity_, left), glm::dot(velocity_, forward)) : 0.0f;
    animate(speed, heading, seconds);

    std::string doing = airborne_ ? std::string("Jumping")
                        : speed < 0.05f ? std::string("Standing")
                        : turning_ != 0 && speed < 0.2f ? std::string("Turning")
                        : speed < speedOf(*walking_) * 1.1f ? std::format("Walking  ·  {:.1f} m/s", speed)
                                                    : std::format("Running  ·  {:.1f} m/s", speed);
    panel_->setText("doing", aiming ? doing + "  ·  facing the camera's way" : doing);
  }

  void draw(IslandContext&, render::Scene& scene) override {
    glm::vec3 target = position_ + glm::vec3(0.0f, 1.0f, 0.0f);
    scene.camera.target = target;
    scene.camera.position = target + distance_ * glm::vec3(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_),
                                                           std::cos(yaw_) * std::cos(pitch_));
    scene.shadows = true;
    scene.shadowDistance = 10.0f;
    // The floor goes with him, in whole squares of its pattern, so he never walks off it.
    glm::vec3 under(std::round(position_.x / 2.0f) * 2.0f, -0.05f, std::round(position_.z / 2.0f) * 2.0f);
    scene.boxes.push_back({glm::scale(glm::translate(glm::mat4(1.0f), under), {60.0f, 0.1f, 60.0f}), glm::vec3(0.35f),
                           render::Surface::Checkered});

    auto pose = std::make_shared<const std::vector<glm::mat4>>(animation::skinning(model_.skeleton, pose_));
    glm::mat4 place = glm::rotate(glm::translate(glm::mat4(1.0f), position_), facing_, glm::vec3(0.0f, 1.0f, 0.0f));
    for (const render::Model& part : model_.parts) {
      render::Model posed = part;
      posed.transform = place * part.transform;
      if (!part.mesh->influences.empty()) posed.pose = pose;
      scene.models.push_back(std::move(posed));
    }
  }

 private:
  void turnCamera(Input& input) {
    glm::vec2 turn = input.value(lookMouse_) * mouseTurn_ + input.value(lookKeys_) * turnSpeed_ +
                     input.value(lookStick_) * stickTurnSpeed_;
    yaw_ -= turn.x;
    pitch_ = std::clamp(pitch_ - turn.y, -0.2f, 1.4f);
    distance_ = std::clamp(distance_ + input.value(zoom_) * zoomSpeed_, 1.5f, 15.0f);
  }

  // His pose at `speed`, going at `heading` from straight ahead: standing blends into walking up to
  // walking speed, and walking into running up to running speed. Every walk and run, whichever way,
  // shares one step cycle (Mixamo's put each foot down at the same share of the way through), played
  // at the length between theirs that his speed and heading call for, so their steps stay together;
  // below walking speed the cycle slows down with him, to half its pace.
  void animate(float speed, float heading, float seconds) {
    if (speed > 0.05f) chooseWay(heading);
    for (std::size_t i = 0; i < ways_.size(); ++i) {
      float target = i == way_ ? 1.0f : 0.0f;
      ways_[i] = target > ways_[i] ? std::min(target, ways_[i] + seconds / kWayBlendSeconds)
                                   : std::max(target, ways_[i] - seconds / kWayBlendSeconds);
    }
    float walkSpeed = speedOf(*walking_), runSpeed = speedOf(*running_);
    float running = std::clamp((speed - walkSpeed) / (runSpeed - walkSpeed), 0.0f, 1.0f);
    float pace = std::clamp(speed / walkSpeed, 0.5f, 1.0f);
    step_ = std::fmod(step_ + seconds * pace / cycle_, 1.0f);
    idleTime_ += seconds;

    auto [walkPose, walkCycle] = gaitPose(*walking_, heading);
    auto [runPose, runCycle] = gaitPose(*running_, heading);
    cycle_ = glm::mix(walkCycle, runCycle, running);
    animation::Pose moving = animation::blend(walkPose, runPose, eased(running));
    animation::Pose standing = idleClip_.sample(idleTime_);
    if (turnShare_ > 0.0f) {
      const animation::Clip& clip = turning_ >= 0 ? (turnLeftClip_.turn > 0.0f ? turnLeftClip_ : turnRightClip_)
                                                  : (turnLeftClip_.turn > 0.0f ? turnRightClip_ : turnLeftClip_);
      standing = animation::blend(standing, clip.sample(turnTime_), eased(turnShare_));
    }
    animation::Pose grounded = animation::blend(standing, moving, eased(speed / walkSpeed));

    // A jump takes over from the ground in a tenth of a second. Landing while moving hands back to
    // walking or running at once; landing standing still lets him bend and stand up first.
    float wanted = 0.0f;
    animation::Pose air;
    if (airborne_) {
      air = airPose();
      wanted = 1.0f;
    } else if (landedFor_ >= 0.0f) {
      air = landingClip_.sample(std::min(touchdown_ + landedFor_, landingClip_.duration * 0.999f));
      bool going = speed > 0.3f * walkSpeed;
      wanted = landedFor_ < (going ? 0.0f : stood_ - touchdown_) ? 1.0f : 0.0f;
    }
    float rate = wanted > airShare_ ? 10.0f : (speed > 0.3f * walkSpeed ? 4.0f : 3.0f);
    airShare_ = wanted > airShare_ ? std::min(wanted, airShare_ + rate * seconds) : std::max(wanted, airShare_ - rate * seconds);
    if (!airborne_ && airShare_ <= 0.0f) landedFor_ = -1.0f;
    pose_ = airShare_ > 0.0f ? animation::blend(grounded, air, eased(airShare_)) : std::move(grounded);
  }

  // Which of the four ways his legs go for `angle`: the nearest, kept until another is clearly
  // nearer, so they don't flicker between two on a diagonal.
  void chooseWay(float angle) {
    if (std::abs(turnBetween(angle, walking_->headings[way_].angle)) > kTurn / 8.0f + 0.15f) way_ = walking_->nearest(angle);
  }

  // A gait's speed for the ways his legs are going now.
  float speedOf(const Gait& gait) const {
    float speed = 0.0f, total = 0.0f;
    for (std::size_t i = 0; i < ways_.size(); ++i) {
      speed += ways_[i] * gait.headings[i].speed;
      total += ways_[i];
    }
    return total > 0.0f ? speed / total : gait.headings[way_].speed;
  }

  // The gait's pose going at `heading`, and its step cycle's length. His legs play the animation for
  // the way they're going, turned at the hips onto his path, while his upper body keeps facing ahead.
  // Blending two ways instead would cross his legs: a side step crosses one leg over the other,
  // the opposite way to a step backward. While the way changes, both play, each turned onto the path.
  std::pair<animation::Pose, float> gaitPose(const Gait& gait, float heading) const {
    animation::Pose pose;
    float cycle = 0.0f, total = 0.0f;
    for (std::size_t i = 0; i < ways_.size(); ++i) {
      if (ways_[i] <= 0.0f) continue;
      const Heading& way = gait.headings[i];
      animation::Pose legs = way.clip->sample(step_ * way.clip->duration);
      turnLegs(legs, turnBetween(way.angle, heading));
      total += ways_[i];
      pose = pose.empty() ? std::move(legs) : animation::blend(pose, legs, ways_[i] / total);
      cycle += ways_[i] * way.clip->duration;
    }
    return {std::move(pose), total > 0.0f ? cycle / total : 1.0f};
  }

  // Turns his legs `angle` about the vertical at the hips, and his upper body back by as much.
  void turnLegs(animation::Pose& pose, float angle) const {
    if (std::abs(angle) < 1e-4f) return;
    auto root = static_cast<std::size_t>(model_.skeleton.root);
    glm::quat turn = glm::angleAxis(angle, glm::vec3(0.0f, 1.0f, 0.0f));
    glm::quat hips = pose[root].rotation;
    pose[root].rotation = turn * hips;
    pose[root].translation = turn * pose[root].translation;
    if (spine_ >= 0) {
      glm::quat& spine = pose[static_cast<std::size_t>(spine_)].rotation;
      spine = glm::inverse(hips) * glm::inverse(turn) * hips * spine;
    }
  }

  // Turns him toward his way, or the camera's while aiming. Moving, he turns smoothly. Standing
  // still while aiming, he holds his ground until the camera looks well away, then steps round on
  // the spot, turning as fast as the turn animation does, so his feet don't slide.
  void turnHim(bool aiming, float camera, float speed, float seconds) {
    bool standing = !airborne_ && speed < 0.2f;
    if (aiming && standing) {
      float off = turnBetween(facing_, camera);
      if (turning_ == 0 && std::abs(off) > kStartTurning) {
        turning_ = off > 0.0f ? 1 : -1;
        turnTime_ = 0.0f;
      }
      if (turning_ != 0) {
        const animation::Clip& clip = turning_ > 0 ? (turnLeftClip_.turn > 0.0f ? turnLeftClip_ : turnRightClip_)
                                                   : (turnLeftClip_.turn > 0.0f ? turnRightClip_ : turnLeftClip_);
        float most = std::abs(clip.turn) * kTurnPace * seconds;
        float step = std::min(std::abs(off), most);
        facing_ += static_cast<float>(turning_) * step;
        turnTime_ += seconds * kTurnPace;
        if (std::abs(off) - step < 0.03f || (off > 0.0f) != (turning_ > 0)) turning_ = 0;
      }
    } else {
      turning_ = 0;
      if (aiming || speed > 0.05f) {
        float toward = aiming ? camera : std::atan2(velocity_.x, velocity_.z);
        float most = facingTurnSpeed_ * seconds;
        facing_ += std::clamp(turnBetween(facing_, toward), -most, most);
      }
    }
    float wanted = turning_ != 0 ? 1.0f : 0.0f;
    turnShare_ = wanted > turnShare_ ? std::min(1.0f, turnShare_ + seconds / 0.15f) : std::max(0.0f, turnShare_ - seconds / 0.2f);
  }

  // His pose in the air: the takeoff, then the mid-air loop, raised by his height. Coming down,
  // the landing takes over, at whichever of its frames has his hips at the height they are now,
  // so his legs reach for the floor as fast as he falls and touch it when he does.
  animation::Pose airPose() const {
    float takeoff = jumpUpClip_.duration * 0.999f;
    animation::Pose pose = airTime_ < takeoff ? jumpUpClip_.sample(airTime_)
                                              : animation::blend(jumpUpClip_.sample(takeoff), fallingClip_.sample(airTime_ - takeoff),
                                                                 eased((airTime_ - takeoff) / 0.15f));
    pose[static_cast<std::size_t>(model_.skeleton.root)].translation.y += height_;
    if (climb_ < 0.0f && height_ < reachFrom_) {
      animation::Pose landing = landingClip_.sample(landingTimeAt(height_));
      pose = animation::blend(pose, landing, eased((reachFrom_ - height_) / 0.12f));
    }
    return pose;
  }

  // Where in the landing his hips are `height` above where they are in mid-air: before he touches
  // down, they come down as he does.
  float landingTimeAt(float height) const {
    float target = height + fallingHips_;
    for (std::size_t f = 0; f + 1 < landingHips_.size(); ++f) {
      float above = landingHips_[f], below = landingHips_[f + 1];
      if (target <= above && target >= below) {
        float share = above > below ? (above - target) / (above - below) : 0.0f;
        return (static_cast<float>(f) + share) / landingClip_.framesPerSecond;
      }
    }
    return target > landingHips_.front() ? 0.0f : static_cast<float>(landingHips_.size() - 1) / landingClip_.framesPerSecond;
  }

  // Learns the landing's shape: its hips' height through the drop to its lowest, from which height
  // above the floor it reaches for it, when he touches down, and when he's standing again.
  void learnLanding() {
    auto root = static_cast<std::size_t>(model_.skeleton.root);
    fallingHips_ = fallingClip_.frames.front()[root].translation.y;
    std::size_t lowest = 0;
    for (std::size_t f = 0; f < landingClip_.frames.size(); ++f) {
      if (landingClip_.frames[f][root].translation.y < landingClip_.frames[lowest][root].translation.y) lowest = f;
    }
    landingHips_.clear();
    for (std::size_t f = 0; f <= lowest; ++f) landingHips_.push_back(landingClip_.frames[f][root].translation.y);
    reachFrom_ = landingHips_.front() - fallingHips_;
    touchdown_ = landingTimeAt(0.0f);
    float standing = landingClip_.frames.back()[root].translation.y;
    stood_ = landingClip_.duration;
    for (std::size_t f = lowest; f < landingClip_.frames.size(); ++f) {
      if (landingClip_.frames[f][root].translation.y >= standing - 0.01f) {
        stood_ = static_cast<float>(f) / landingClip_.framesPerSecond;
        break;
      }
    }
  }

  float turnSpeed_ = 1.8f, stickTurnSpeed_ = 2.4f, mouseTurn_ = 0.006f, zoomSpeed_ = 1.2f;
  static constexpr float kWayBlendSeconds = 0.2f;  // how long his legs take to change from one way to another
  static constexpr float kStartTurning = 0.5f;     // radians the camera looks away before he steps round to face it
  static constexpr float kTurnPace = 1.5f;         // how much faster than recorded he steps round
  float acceleration_ = 12.0f, facingTurnSpeed_ = 10.0f;
  float jumpHeight_ = 0.8f, gravity_ = 9.8f, airControl_ = 0.3f;
  float yaw_ = 0.5f, pitch_ = 0.25f, distance_ = 4.5f;
  Axis2DAction move_, lookMouse_, lookKeys_, lookStick_;
  AxisAction zoom_;
  ButtonAction run_, aim_, jump_, quit_;
  ui::Document* panel_ = nullptr;

  assets::ModelFile model_;
  animation::Clip idleClip_, walkClip_, runClip_, walkLeftClip_, walkRightClip_, walkBackClip_, runLeftClip_, runRightClip_,
      runBackClip_, turnLeftClip_, turnRightClip_;
  animation::Clip jumpUpClip_, fallingClip_, landingClip_;
  std::optional<Gait> walking_, running_;
  // The landing's shape, from learnLanding().
  std::vector<float> landingHips_;
  float fallingHips_ = 0.0f, reachFrom_ = 0.0f, touchdown_ = 0.0f, stood_ = 0.0f;
  float idleTime_ = 0.0f;
  float step_ = 0.0f;   // how far through the step cycle walking and running share, from 0 to 1
  float cycle_ = 1.0f;  // that cycle's length in seconds, as of the last frame
  std::size_t way_ = 0;                        // the heading his legs follow: ahead, left, back or right
  std::array<float, 4> ways_{1.0f, 0.0f, 0.0f, 0.0f};  // how much each heading shows, as his legs change way
  int spine_ = -1;                             // the bone above his hips, turned back when his legs turn
  int turning_ = 0;                            // stepping round on the spot: 1 toward his left, -1 right, 0 not
  float turnTime_ = 0.0f, turnShare_ = 0.0f;   // how far into the turn animation, and how much it shows
  animation::Pose pose_;
  glm::vec3 position_{0.0f}, velocity_{0.0f};
  float facing_ = 0.0f;  // radians about the vertical; 0 faces +z, the way his animations go
  bool airborne_ = false;
  float height_ = 0.0f, climb_ = 0.0f;  // above the floor, and how fast he's rising, in meters and meters a second
  float airTime_ = 0.0f;                // seconds since he jumped
  float landedFor_ = -1.0f;             // seconds since he landed, while the landing still shows; else below zero
  float airShare_ = 0.0f;               // how much the jump shows over the ground's pose, from 0 to 1
};

}  // namespace
}  // namespace archipelago::motion

ARCHIPELAGO_ISLAND(motion, "Motion", Demo, archipelago::motion::Motion)
