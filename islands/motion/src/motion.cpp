// A character made with Adobe Mixamo, standing on a floor to orbit around. Its files arrive with
// the island's downloads; until the model can be drawn, a person-sized block stands in for it,
// and a panel lists what was downloaded.

#include <archipelago/engine/island.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

namespace archipelago::motion {
namespace {

using namespace input;

constexpr glm::vec3 kTarget{0.0f, 1.0f, 0.0f};

constexpr const char* kPanel = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; pointer-events: none; }
#panel { position: absolute; left: 16dp; top: 16dp; padding: 10dp 14dp; background-color: #10151ce0; color: #e8eef5; }
#title { font-weight: bold; margin-bottom: 6dp; }
.where { color: #a9b6c4; }
</style>
</head>
<body><div id="panel"><div id="title">Downloaded files</div><div id="files"></div></div></body>
</rml>
)";

std::string escape(const std::string& text) {
  std::string out;
  for (char c : text) {
    if (c == '<') {
      out += "&lt;";
    } else if (c == '&') {
      out += "&amp;";
    } else {
      out += c;
    }
  }
  return out;
}

class Motion final : public Island {
 public:
  void start(IslandContext& context) override {
    Tuning& tuning = context.tuning();
    tuning.bind("camera.turn_speed", turnSpeed_);
    tuning.bind("camera.stick_turn_speed", stickTurnSpeed_);
    tuning.bind("camera.mouse_turn", mouseTurn_);
    tuning.bind("camera.zoom_speed", zoomSpeed_);

    Input& input = context.input();
    lookMouse_ = input.addAxis2D("look_mouse", {MouseMotion{1.0f, MouseButton::Right}});
    lookKeys_ = input.addAxis2D("look_keys", {KeyQuad{Key::W, Key::S, Key::A, Key::D, 1.0f},
                                              KeyQuad{Key::Up, Key::Down, Key::Left, Key::Right, 1.0f}});
    lookStick_ = input.addAxis2D("look_stick", {Stick{ControllerStick::Right, 1.0f}, Stick{ControllerStick::Left, 1.0f}});
    zoom_ = input.addAxis("zoom", {MouseWheel{-0.1f}, KeyPair{Key::E, Key::Q, 1.0f},
                                   TriggerPair{ControllerTrigger::Right, ControllerTrigger::Left, 1.0f}});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});

    std::string rows;
    for (const Cargo::File& file : context.cargo().files()) {
      rows += std::format("<div>{} <span class=\"where\">{:.1f} MB, in {}</span></div>", escape(file.path),
                          static_cast<double>(file.size) / 1e6, escape(file.location.parent_path().string()));
    }
    context.ui().load(kPanel).setMarkup("files", rows);
  }

  void update(IslandContext& context, float) override {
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
  }

  void draw(IslandContext&, render::Scene& scene) override {
    scene.camera.target = kTarget;
    scene.camera.position = kTarget + distance_ * glm::vec3(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_),
                                                             std::cos(yaw_) * std::cos(pitch_));
    scene.shadows = true;
    scene.shadowDistance = 20.0f;
    scene.boxes.push_back({glm::scale(glm::translate(glm::mat4(1.0f), {0.0f, -0.05f, 0.0f}), {20.0f, 0.1f, 20.0f}),
                           glm::vec3(0.35f), render::Surface::Checkered});
    // The stand-in: about a person's height, width and depth.
    scene.boxes.push_back({glm::scale(glm::translate(glm::mat4(1.0f), {0.0f, 0.9f, 0.0f}), {0.5f, 1.8f, 0.3f}),
                           glm::vec3(0.55f, 0.57f, 0.6f), render::Surface::Plain});
  }

 private:
  float turnSpeed_ = 1.8f, stickTurnSpeed_ = 2.4f, mouseTurn_ = 0.006f, zoomSpeed_ = 1.2f;
  float yaw_ = 0.5f, pitch_ = 0.25f, distance_ = 4.5f;
  Axis2DAction lookMouse_, lookKeys_, lookStick_;
  AxisAction zoom_;
  ButtonAction quit_;
};

}  // namespace
}  // namespace archipelago::motion

ARCHIPELAGO_ISLAND(motion, "Motion", Demo, archipelago::motion::Motion)
