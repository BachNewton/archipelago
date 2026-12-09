// A character made with Adobe Mixamo, playing its animations on a floor to orbit around. Walks and
// runs carry him across the floor by the ground they cover, the camera following, so his feet
// can be seen to match the ground. A panel says what the model holds and which animation plays.
// Its files arrive with the island's downloads.

#include <archipelago/animation/animation.hpp>
#include <archipelago/assets/model_file.hpp>
#include <archipelago/engine/island.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace archipelago::motion {
namespace {

using namespace input;

constexpr const char* kCharacter = "Exo Gray.fbx";
constexpr const char* kAnimations = "animations/";
// The animations to show first, in this order; any others follow by name.
constexpr const char* kFirst[] = {"idle", "walking", "standard run", "jump"};

constexpr const char* kPanel = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; pointer-events: none; }
#panel { position: absolute; left: 16dp; top: 16dp; padding: 10dp 14dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-weight: bold; margin-bottom: 6dp; }
#details { color: #a9b6c4; margin-bottom: 8dp; }
#clip { font-weight: bold; }
#hint { position: absolute; left: 0; right: 0; bottom: 18dp; text-align: center; color: #5b6673; }
</style>
</head>
<body>
<div id="panel"><div id="title">Exo Gray</div><div id="details"></div><div id="clip"></div></div>
<div id="hint"></div>
</body>
</rml>
)";

constexpr char kKeyboardHint[] =
    "Space or Backspace for the next or previous animation · Hold the right mouse button, or WASD, to orbit · Wheel to zoom · Esc to leave";
constexpr char kControllerHint[] = "RB or LB for the next or previous animation · Right stick to orbit · Triggers to zoom · Back to leave";

// A count with its thousands apart: 33,632.
std::string count(std::size_t value) {
  std::string digits = std::to_string(value);
  for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
  return digits;
}

std::string capitalized(std::string text) {
  if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = static_cast<char>(text[0] - 'a' + 'A');
  return text;
}

class Motion final : public Island {
 public:
  void start(IslandContext& context) override {
    Tuning& tuning = context.tuning();
    tuning.bind("camera.turn_speed", turnSpeed_);
    tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
    tuning.bind("camera.mouse_turn", mouseTurn_);
    tuning.bind("camera.zoom_speed", zoomSpeed_);
    tuning.bind("animation.blend_seconds", blendSeconds_);

    Input& input = context.input();
    lookMouse_ = input.addAxis2D("look_mouse", {MouseMotion{1.0f, MouseButton::Right}});
    lookKeys_ = input.addAxis2D("look_keys", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f},
                                              KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}});
    lookStick_ = input.addAxis2D("look_stick", {Stick{ControllerStick::Right, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
    zoom_ = input.addAxis("zoom", {MouseWheel{-0.1f}, KeyPair{Key::E, Key::Q, 1.0f},
                                   TriggerPair{ControllerTrigger::Right, ControllerTrigger::Left, 1.0f}});
    next_ = input.addButton("next_animation", {Key::Space, ControllerButton::RightShoulder, ControllerButton::DpadRight});
    previous_ = input.addButton("previous_animation", {Key::Backspace, ControllerButton::LeftShoulder, ControllerButton::DpadLeft});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});

    model_ = assets::loadModel(context.cargo().path(kCharacter));
    loadClips(context.cargo());
    pose_ = clips_.empty() ? animation::Pose{} : clips_.front().sample(0.0f);

    panel_ = &context.ui().load(kPanel);
    panel_->setText("details", std::format("{} triangles, {} bones, {} pictures, {} animations", count(model_.triangles),
                                           count(model_.bones), count(model_.textures), clips_.size()));
    showClip();
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    glm::vec2 turn = input.value(lookMouse_) * mouseTurn_ + input.value(lookKeys_) * turnSpeed_ +
                     input.value(lookStick_) * stickTurnSpeed_;
    yaw_ -= turn.x;
    pitch_ = std::clamp(pitch_ - turn.y, -0.2f, 1.4f);
    distance_ = std::clamp(distance_ + input.value(zoom_) * zoomSpeed_, 1.5f, 15.0f);
    panel_->setText("hint", input.lastDevice() == Device::Controller ? kControllerHint : kKeyboardHint);

    if (clips_.empty()) return;
    int step = (input.pressed(next_) ? 1 : 0) - (input.pressed(previous_) ? 1 : 0);
    if (step != 0) {
      // The new animation blends in from wherever the old one had got to.
      from_ = pose_;
      fromTravel_ = travel_;
      auto size = static_cast<int>(clips_.size());
      current_ = static_cast<std::size_t>((static_cast<int>(current_) + step + size) % size);
      time_ = 0.0f;
      blended_ = 0.0f;
      showClip();
    }

    const animation::Clip& clip = clips_[current_];
    time_ += seconds;
    blended_ = blendSeconds_ > 0.0f ? std::min(1.0f, blended_ + seconds / blendSeconds_) : 1.0f;
    float share = blended_ * blended_ * (3.0f - 2.0f * blended_);
    pose_ = animation::blend(from_, clip.sample(time_), share);
    travel_ = glm::mix(fromTravel_, clip.travel, share);
    position_ += travel_ * seconds;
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
    glm::mat4 place = glm::translate(glm::mat4(1.0f), position_);
    for (const render::Model& part : model_.parts) {
      render::Model posed = part;
      posed.transform = place * part.transform;
      if (!part.mesh->influences.empty()) posed.pose = pose;
      scene.models.push_back(std::move(posed));
    }
  }

 private:
  void loadClips(const Cargo& cargo) {
    for (const Cargo::File& file : cargo.files()) {
      if (file.path.starts_with(kAnimations)) clips_.push_back(assets::loadClip(file.location, model_.skeleton));
    }
    auto order = [](const animation::Clip& clip) {
      auto first = std::ranges::find(kFirst, clip.name);
      return std::pair(static_cast<int>(first - std::begin(kFirst)), clip.name);
    };
    std::ranges::sort(clips_, {}, order);
  }

  void showClip() {
    if (clips_.empty()) return;
    const animation::Clip& clip = clips_[current_];
    float speed = glm::length(clip.travel);
    std::string moving = speed < 0.05f ? "in place" : std::format("{:.1f} m/s", speed);
    panel_->setText("clip", std::format("{}  ·  {} of {}  ·  {}", capitalized(clip.name), current_ + 1, clips_.size(), moving));
  }

  float turnSpeed_ = 1.8f, stickTurnSpeed_ = 2.4f, mouseTurn_ = 0.006f, zoomSpeed_ = 1.2f;
  float blendSeconds_ = 0.25f;
  float yaw_ = 0.5f, pitch_ = 0.25f, distance_ = 4.5f;
  Axis2DAction lookMouse_, lookKeys_, lookStick_;
  AxisAction zoom_;
  ButtonAction next_, previous_, quit_;
  ui::Document* panel_ = nullptr;

  assets::ModelFile model_;
  std::vector<animation::Clip> clips_;
  std::size_t current_ = 0;
  float time_ = 0.0f;
  float blended_ = 1.0f;         // how far the current animation has blended in, from 0 to 1
  animation::Pose pose_, from_;  // the pose now, and the one the current animation blends in from
  glm::vec3 travel_{0.0f}, fromTravel_{0.0f};
  glm::vec3 position_{0.0f};
};

}  // namespace
}  // namespace archipelago::motion

ARCHIPELAGO_ISLAND(motion, "Motion", Demo, archipelago::motion::Motion)
