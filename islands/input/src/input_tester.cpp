// A tool for trying input out: the keyboard, the mouse and every connected controller, drawn on
// screen and lit as they're used, with the raw values the engine reads from them.

#include "keyboard_layout.hpp"

#include <archipelago/engine/island.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace archipelago::input_tester {
namespace {

using namespace input;

constexpr const char* kDocument = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; font-size: 13dp; color: #e8edf2; }
#page { width: 1488dp; margin: 0 auto; padding-top: 20dp; }
#header { height: 62dp; }
#title { font-size: 26dp; font-weight: bold; color: #ffffff; }
#hint { font-size: 13dp; color: #8893a0; margin-top: 4dp; }
.panel { padding: 14dp 16dp; background-color: #10151ce8; border: 1dp #3a4a5c; }
.heading { font-weight: bold; font-size: 14dp; color: #8fb8e0; height: 26dp; }
.label { color: #8893a0; }

#top { display: flex; flex-direction: row; justify-content: space-between; }
#keyboard-panel { width: 1008dp; }
#keyboard { position: relative; width: 1008dp; height: 282dp; }
.key { position: absolute; text-align: center; font-size: 12dp; color: #8d99a6; background-color: #19212b; border: 1dp #2c3846; border-radius: 4dp; }
.key.used { color: #dfe7ef; border-color: #4f6f8f; background-color: #1d2a39; }
.key.on { background-color: #5fb4ff; border-color: #a8d6ff; color: #06101c; font-weight: bold; }
#recent-row { display: flex; flex-direction: row; align-items: center; margin-top: 14dp; height: 28dp; }
#recent-row .label { width: 116dp; }
#recent { display: flex; flex-direction: row; }
.chip { padding: 4dp 9dp; margin-right: 6dp; background-color: #19212b; border: 1dp #2c3846; border-radius: 4dp; color: #a9b6c4; white-space: nowrap; }
.chip.newest { color: #ffffff; border-color: #5fb4ff; }

#mouse-panel { width: 400dp; }
#mouse-art { position: relative; height: 204dp; }
#m-body { position: absolute; left: 44dp; top: 0; width: 118dp; height: 194dp; border: 1dp #3a4a5c; border-radius: 60dp 60dp 52dp 52dp; background-color: #141b24; }
.mb { position: absolute; top: 0; width: 57dp; height: 84dp; border: 1dp #3a4a5c; background-color: #19212b; color: #8d99a6; text-align: center; padding-top: 0; line-height: 140dp; font-size: 11dp; }
#m-left { left: 44dp; border-radius: 60dp 0 0 0; }
#m-right { left: 103dp; border-radius: 0 60dp 0 0; }
#m-middle { position: absolute; left: 93dp; top: 16dp; width: 18dp; height: 42dp; border: 1dp #4f6f8f; border-radius: 9dp; background-color: #27323f; }
.side { position: absolute; left: 0; width: 38dp; height: 24dp; line-height: 24dp; font-size: 10dp; text-align: center; color: #8d99a6; background-color: #19212b; border: 1dp #3a4a5c; border-radius: 4dp; }
#m-forward { top: 98dp; }
#m-back { top: 128dp; }
.arrow { position: absolute; left: 172dp; width: 20dp; text-align: center; font-size: 16dp; color: #2f3b49; }
#m-up { top: 10dp; }
#m-down { top: 44dp; }
.arrow.on { color: #5fb4ff; }
.mb.on, .side.on, #m-middle.on { background-color: #5fb4ff; border-color: #a8d6ff; color: #06101c; font-weight: bold; }
#screen { position: absolute; left: 206dp; top: 0; width: 194dp; height: 109dp; border: 1dp #3a4a5c; background-color: #0b0f15; }
#cursor { position: absolute; width: 10dp; height: 10dp; border-radius: 5dp; background-color: #5fb4ff; }
#cursor.away { background-color: transparent; }
#screen-caption { position: absolute; left: 206dp; top: 118dp; width: 194dp; text-align: center; font-size: 11dp; color: #8893a0; }
.row { display: flex; flex-direction: row; height: 22dp; }
.row .label { width: 96dp; }

#controllers { display: flex; flex-direction: row; justify-content: center; margin-top: 16dp; }
#none { width: 1454dp; height: 120dp; text-align: center; }
#none .big { font-size: 20dp; color: #c8d2dc; margin-top: 30dp; }
#none .label { margin-top: 8dp; }
.card { width: 704dp; margin: 0 8dp; }
.card-head { display: flex; flex-direction: row; justify-content: space-between; height: 46dp; }
.name { font-size: 16dp; font-weight: bold; color: #ffffff; }
.type { font-size: 12dp; color: #8893a0; margin-top: 2dp; }
.rumble { padding: 6dp 10dp; height: 18dp; background-color: #19212b; border: 1dp #3a4a5c; border-radius: 4dp; color: #c8d2dc; }
.rumble:hover { border-color: #5fb4ff; }
.rumble.active { background-color: #3a3220; border-color: #ffe29a; color: #ffe29a; }
.rumble.none { color: #5d6875; }
.pad { position: relative; width: 704dp; height: 226dp; }
.button { position: absolute; text-align: center; font-size: 12dp; color: #a9b6c4; background-color: #19212b; border: 1dp #3a4a5c; }
.button.on { background-color: #5fb4ff; border-color: #a8d6ff; color: #06101c; font-weight: bold; }
.round { border-radius: 16dp; }
.pill { border-radius: 11dp; }
.trigger { position: absolute; top: 0; width: 170dp; height: 20dp; display: flex; flex-direction: row; align-items: center; }
.tname { width: 30dp; color: #a9b6c4; }
.track { position: relative; width: 96dp; height: 12dp; background-color: #19212b; border: 1dp #3a4a5c; }
.fill { position: absolute; left: 0; top: 0; height: 12dp; width: 0; background-color: #5fb4ff; }
.half { position: absolute; left: 48dp; top: -3dp; width: 1dp; height: 18dp; background-color: #8893a0; }
.tvalue { width: 44dp; text-align: right; color: #c8d2dc; }
.stick { position: absolute; top: 58dp; width: 116dp; height: 116dp; border: 2dp #3a4a5c; border-radius: 60dp; background-color: #141b24; }
.stick.on { border-color: #5fb4ff; background-color: #1d2a39; }
.cross-h { position: absolute; left: 0; top: 58dp; width: 116dp; height: 1dp; background-color: #232d39; }
.cross-v { position: absolute; left: 58dp; top: 0; width: 1dp; height: 116dp; background-color: #232d39; }
.deadzone { position: absolute; border: 1dp #4f6f8f; background-color: #1f2a37; }
.dot { position: absolute; width: 14dp; height: 14dp; border-radius: 7dp; background-color: #5d6875; }
.dot.live { background-color: #5fb4ff; }
.values { position: absolute; top: 182dp; width: 170dp; text-align: center; color: #c8d2dc; }
.legend { position: absolute; top: 204dp; width: 170dp; text-align: center; font-size: 11dp; color: #8893a0; }
.held-line { margin-top: 4dp; color: #8893a0; height: 18dp; }
.held-line span { color: #e8edf2; }
</style>
</head>
<body>
<div id="page">
  <div id="header"><div id="title">Input</div><div id="hint"></div></div>
  <div id="top">
    <div class="panel" id="keyboard-panel">
      <div class="heading">Keyboard</div>
      <div id="keyboard"></div>
      <div id="recent-row"><div class="label">Last pressed</div><div id="recent"></div></div>
    </div>
    <div class="panel" id="mouse-panel">
      <div class="heading">Mouse</div>
      <div id="mouse-art">
        <div id="m-body"></div>
        <div id="m-left" class="mb">L</div><div id="m-right" class="mb">R</div>
        <div id="m-middle"></div>
        <div id="m-forward" class="side">Fwd</div><div id="m-back" class="side">Back</div>
        <div id="m-up" class="arrow">▲</div><div id="m-down" class="arrow">▼</div>
        <div id="screen"><div id="cursor"></div></div>
        <div id="screen-caption">the window</div>
      </div>
      <div class="row"><div class="label">Position</div><div id="m-position"></div></div>
      <div class="row"><div class="label">Moving</div><div id="m-motion"></div></div>
      <div class="row"><div class="label">Wheel</div><div id="m-wheel"></div></div>
    </div>
  </div>
  <div id="controllers"></div>
</div>
</body>
</rml>
)";

constexpr float kKeyPitch = 44.0f;   // a key width, in dp, gap included
constexpr float kKeyGap = 4.0f;
constexpr std::size_t kRecentKeys = 12;
constexpr float kWheelGlowSeconds = 0.2f;   // how long a wheel arrow stays lit after a notch
constexpr float kSpeedSmoothing = 0.15f;    // seconds over which the mouse's speed settles
constexpr float kRumbleRefresh = 0.5f;      // how often a steady rumble is asked for again
constexpr float kScreenWidth = 194.0f;      // the window's miniature, in dp
constexpr float kStickInner = 116.0f;       // a stick's circle inside its border, in dp
constexpr float kDot = 14.0f;

// Sends the document only what changed: it looks each element up by id on every call.
class View {
 public:
  explicit View(ui::Document& document) : document_(document) {}

  void setClass(const std::string& id, std::string_view name, bool on) {
    if (remember(id + "." + std::string(name), on ? "1" : "0")) document_.setClass(id, name, on);
  }
  void setText(const std::string& id, const std::string& text) {
    if (remember(id, text)) document_.setText(id, text);
  }
  void setMarkup(const std::string& id, const std::string& rml) {
    if (remember(id, rml)) document_.setMarkup(id, rml);
  }
  void setStyle(const std::string& id, std::string_view property, const std::string& value) {
    if (remember(id + ":" + std::string(property), value)) document_.setStyle(id, property, value);
  }
  // Forgets what was sent to elements whose ids start with `prefix`, once they've been made anew.
  void forget(std::string_view prefix) {
    std::erase_if(sent_, [&](const auto& entry) { return entry.first.starts_with(prefix); });
  }

 private:
  bool remember(const std::string& key, const std::string& value) {
    auto [at, added] = sent_.try_emplace(key, value);
    if (added) return true;
    if (at->second == value) return false;
    at->second = value;
    return true;
  }

  ui::Document& document_;
  std::unordered_map<std::string, std::string> sent_;
};

// What a controller's buttons are called, by its family.
struct ButtonNames {
  const char* leftShoulder;
  const char* rightShoulder;
  const char* leftTrigger;
  const char* rightTrigger;
  const char* back;
  const char* start;
  const char* guide;
  const char* misc;
  const char* leftStick;
  const char* rightStick;
};

ButtonNames buttonNames(const Controller& controller) {
  if (controller.type.starts_with("PlayStation")) {
    const char* back = controller.type == "PlayStation 5" ? "Create" : controller.type == "PlayStation 4" ? "Share" : "Select";
    return {"L1", "R1", "L2", "R2", back, controller.type == "PlayStation 3" ? "Start" : "Options", "PS", "Mic", "L3", "R3"};
  }
  if (controller.type.starts_with("Switch") || controller.type.find("Joy-Con") != std::string::npos) {
    return {"L", "R", "ZL", "ZR", "−", "+", "Home", "Capture", "LS", "RS"};
  }
  if (controller.type == "Xbox 360") return {"LB", "RB", "LT", "RT", "Back", "Start", "Guide", "Share", "LS", "RS"};
  return {"LB", "RB", "LT", "RT", "View", "Menu", "Xbox", "Share", "LS", "RS"};
}

// A face button's label as drawn: PlayStation's shapes as symbols, others as they are; its
// position when the controller doesn't say.
std::string faceSymbol(const std::string& label, const char* position) {
  if (label == "Cross") return "✕";
  if (label == "Circle") return "○";
  if (label == "Square") return "□";
  if (label == "Triangle") return "△";
  if (label.empty()) return std::string(1, position[0]);
  return label;
}

// The name a button goes by in the list of what's held.
std::string buttonName(const Controller& controller, ControllerButton button) {
  ButtonNames names = buttonNames(controller);
  auto face = [&](int index, const char* position) {
    return controller.faceLabels[index].empty() ? std::string(position) : controller.faceLabels[index];
  };
  switch (button) {
    case ControllerButton::South: return face(0, "South");
    case ControllerButton::East: return face(1, "East");
    case ControllerButton::West: return face(2, "West");
    case ControllerButton::North: return face(3, "North");
    case ControllerButton::Back: return names.back;
    case ControllerButton::Start: return names.start;
    case ControllerButton::LeftStickPress: return names.leftStick;
    case ControllerButton::RightStickPress: return names.rightStick;
    case ControllerButton::LeftShoulder: return names.leftShoulder;
    case ControllerButton::RightShoulder: return names.rightShoulder;
    case ControllerButton::DpadUp: return "D-pad up";
    case ControllerButton::DpadDown: return "D-pad down";
    case ControllerButton::DpadLeft: return "D-pad left";
    case ControllerButton::DpadRight: return "D-pad right";
    case ControllerButton::Guide: return names.guide;
    case ControllerButton::Misc: return names.misc;
    case ControllerButton::Touchpad: return "Touchpad";
  }
  return "";
}

// Where each button is drawn on a controller's card, in dp from the top left of its pad.
struct ButtonSpot {
  ControllerButton button;
  const char* id;
  float x, y, width, height;
  const char* shape;  // "round", "pill" or ""
};

constexpr ButtonSpot kButtonSpots[] = {
    {ControllerButton::LeftShoulder, "lb", 25, 28, 120, 22, "pill"},
    {ControllerButton::RightShoulder, "rb", 559, 28, 120, 22, "pill"},
    {ControllerButton::DpadUp, "up", 210, 100, 30, 30, ""},
    {ControllerButton::DpadDown, "down", 210, 160, 30, 30, ""},
    {ControllerButton::DpadLeft, "left", 180, 130, 30, 30, ""},
    {ControllerButton::DpadRight, "right", 240, 130, 30, 30, ""},
    {ControllerButton::North, "north", 463, 96, 32, 32, "round"},
    {ControllerButton::South, "south", 463, 162, 32, 32, "round"},
    {ControllerButton::West, "west", 430, 129, 32, 32, "round"},
    {ControllerButton::East, "east", 496, 129, 32, 32, "round"},
    {ControllerButton::Touchpad, "touchpad", 297, 0, 110, 22, ""},
    {ControllerButton::Back, "back", 272, 40, 56, 22, "pill"},
    {ControllerButton::Guide, "guide", 331, 38, 42, 26, "pill"},
    {ControllerButton::Start, "start", 376, 40, 56, 22, "pill"},
    {ControllerButton::Misc, "misc", 317, 76, 80, 22, "pill"},
};

std::string label(const Controller& controller, ControllerButton button) {
  ButtonNames names = buttonNames(controller);
  switch (button) {
    case ControllerButton::South: return faceSymbol(controller.faceLabels[0], "South");
    case ControllerButton::East: return faceSymbol(controller.faceLabels[1], "East");
    case ControllerButton::West: return faceSymbol(controller.faceLabels[2], "West");
    case ControllerButton::North: return faceSymbol(controller.faceLabels[3], "North");
    case ControllerButton::DpadUp: return "↑";
    case ControllerButton::DpadDown: return "↓";
    case ControllerButton::DpadLeft: return "←";
    case ControllerButton::DpadRight: return "→";
    default: return buttonName(controller, button);
  }
}

std::string escape(std::string_view text) {
  std::string out;
  for (char c : text) {
    switch (c) {
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '&': out += "&amp;"; break;
      case '"': out += "&quot;"; break;
      default: out += c;
    }
  }
  return out;
}

std::string keyboardMarkup() {
  std::string rml;
  for (const KeyCap& cap : kKeyboard) {
    float width = cap.width * kKeyPitch - kKeyGap;
    float height = cap.height * kKeyPitch - kKeyGap;
    rml += std::format(R"(<div class="key" id="k{}" style="left: {}dp; top: {}dp; width: {}dp; height: {}dp; line-height: {}dp;">{}</div>)",
                       static_cast<int>(cap.key), cap.x * kKeyPitch, cap.y * kKeyPitch, width - 2.0f, height - 2.0f,
                       height - 2.0f, escape(cap.label));
  }
  return rml;
}

std::string triggerMarkup(const std::string& prefix, const char* id, const char* name, float x) {
  return std::format(R"(<div class="trigger" style="left: {}dp;"><div class="tname">{}</div><div class="track"><div class="fill" id="{}{}"></div><div class="half"></div></div><div class="tvalue" id="{}{}-value"></div></div>)",
                     x, escape(name), prefix, id, prefix, id);
}

std::string stickMarkup(const std::string& prefix, const char* id, const char* name, float x) {
  float zone = kStickDeadZone * kStickInner;
  float center = kStickInner * 0.5f;
  return std::format(
      R"(<div class="stick" id="{0}{1}" style="left: {2}dp;"><div class="cross-h"></div><div class="cross-v"></div>)"
      R"(<div class="deadzone" style="left: {3}dp; top: {3}dp; width: {4}dp; height: {4}dp; border-radius: {5}dp;"></div>)"
      R"(<div class="dot" id="{0}{1}-dot"></div></div>)"
      R"(<div class="values" id="{0}{1}-values" style="left: {6}dp;"></div>)"
      R"(<div class="legend" style="left: {6}dp;">{7} · dead zone {8:.2f}</div>)",
      prefix, id, x, center - zone - 1.0f, zone * 2.0f, zone + 1.0f, x - 27.0f, escape(name), kStickDeadZone);
}

std::string cardMarkup(std::size_t index, const Controller& controller) {
  std::string prefix = std::format("ctl{}-", index);
  ButtonNames names = buttonNames(controller);
  std::string rumble = controller.canRumble
                           ? std::format(R"(<div class="rumble" id="{}rumble"></div>)", prefix)
                           : std::string(R"(<div class="rumble none">Can't rumble</div>)");
  std::string pad;
  pad += triggerMarkup(prefix, "lt", names.leftTrigger, 0.0f);
  pad += triggerMarkup(prefix, "rt", names.rightTrigger, 534.0f);
  for (const ButtonSpot& spot : kButtonSpots) {
    float inner = spot.height - 2.0f;
    pad += std::format(R"(<div class="button {}" id="{}{}" style="left: {}dp; top: {}dp; width: {}dp; height: {}dp; line-height: {}dp;">{}</div>)",
                       spot.shape, prefix, spot.id, spot.x, spot.y, spot.width - 2.0f, inner, inner,
                       escape(label(controller, spot.button)));
  }
  pad += stickMarkup(prefix, "ls", names.leftStick, 27.0f);
  pad += stickMarkup(prefix, "rs", names.rightStick, 561.0f);
  return std::format(
      R"(<div class="panel card"><div class="card-head"><div><div class="name">{}</div><div class="type">{}</div></div>{}</div>)"
      R"(<div class="pad">{}</div><div class="held-line">Held: <span id="{}held"></span></div></div>)",
      escape(controller.name), escape(controller.type), rumble, pad, prefix);
}

// "+0.12"
std::string signedValue(float value) { return std::format("{:+.2f}", value); }

// One of eight arrows for a direction on screen, y down.
const char* arrow(glm::vec2 direction) {
  static constexpr const char* kArrows[] = {"→", "↘", "↓", "↙", "←", "↖", "↑", "↗"};
  float turns = std::atan2(direction.y, direction.x) / 6.2831853f;
  int sector = static_cast<int>(std::lround(turns * 8.0f)) & 7;
  return kArrows[sector];
}

// 1,240
std::string grouped(long long value) {
  std::string digits = std::to_string(value);
  for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
  return digits;
}

class InputTester final : public Island {
 public:
  bool hasWorld() const override { return false; }

  void start(IslandContext& context) override {
    quit_ = context.input().addButton("quit", {Key::Escape, ControllerButton::Back});
    context.debug().toggle("Rumble with the triggers", rumbleWithTriggers_);
    document_ = &context.ui().load(kDocument);
    view_ = std::make_unique<View>(*document_);
    document_->setMarkup("keyboard", keyboardMarkup());
  }

  void update(IslandContext& context, float seconds) override {
    Input& input = context.input();
    if (input.pressed(quit_)) {
      context.quit();
      return;
    }
    const Devices& devices = input.devices();
    for (const std::string& id : document_->takeClicks()) {
      if (id.ends_with("-rumble")) rumbleWithTriggers_ = !rumbleWithTriggers_;
    }
    view_->setText("hint", input.lastDevice() == Device::Controller
                               ? "Press anything · Back quits · both sticks pressed in open the debug menu"
                               : "Press any key, click, scroll and move the mouse · Esc quits · ~ opens the debug menu");
    showKeyboard(devices);
    showMouse(context, devices, seconds);
    showControllers(devices);
    rumble(input, devices, seconds);
  }

  void draw(IslandContext& context, render::Scene& scene) override {
    (void)context;
    scene.skyColor = glm::vec3(0.010f, 0.014f, 0.022f);
  }

 private:
  void showKeyboard(const Devices& devices) {
    for (Key key : devices.keysPressed) {
      used_[static_cast<std::size_t>(key) & 0xFF] = true;
      std::string_view named = name(key);
      recent_.push_front(named.empty() ? std::format("Key {}", static_cast<int>(key)) : std::string(named));
      if (recent_.size() > kRecentKeys) recent_.pop_back();
    }
    for (const KeyCap& cap : kKeyboard) {
      std::string id = std::format("k{}", static_cast<int>(cap.key));
      view_->setClass(id, "on", devices.isHeld(cap.key));
      view_->setClass(id, "used", used_[static_cast<std::size_t>(cap.key)]);
    }
    std::string chips;
    for (std::size_t i = 0; i < recent_.size(); ++i) {
      chips += std::format(R"(<div class="chip{}">{}</div>)", i == 0 ? " newest" : "", escape(recent_[i]));
    }
    if (chips.empty()) chips = R"(<div class="label">nothing yet</div>)";
    view_->setMarkup("recent", chips);
  }

  void showMouse(IslandContext& context, const Devices& devices, float seconds) {
    view_->setClass("m-left", "on", devices.isHeld(MouseButton::Left));
    view_->setClass("m-right", "on", devices.isHeld(MouseButton::Right));
    view_->setClass("m-middle", "on", devices.isHeld(MouseButton::Middle));
    view_->setClass("m-back", "on", devices.isHeld(MouseButton::Back));
    view_->setClass("m-forward", "on", devices.isHeld(MouseButton::Forward));

    if (devices.wheel.y > 0.0f) upGlow_ = kWheelGlowSeconds;
    if (devices.wheel.y < 0.0f) downGlow_ = kWheelGlowSeconds;
    upGlow_ = std::max(0.0f, upGlow_ - seconds);
    downGlow_ = std::max(0.0f, downGlow_ - seconds);
    view_->setClass("m-up", "on", upGlow_ > 0.0f);
    view_->setClass("m-down", "on", downGlow_ > 0.0f);
    (devices.wheel.y > 0.0f ? wheelUp_ : wheelDown_) += std::abs(devices.wheel.y);
    (devices.wheel.x > 0.0f ? wheelRight_ : wheelLeft_) += std::abs(devices.wheel.x);
    std::string wheel = std::format("▲ {:g} · ▼ {:g}", wheelUp_, wheelDown_);
    if (wheelLeft_ + wheelRight_ > 0.0f) wheel += std::format("   ◀ {:g} · ▶ {:g}", wheelLeft_, wheelRight_);
    view_->setText("m-wheel", wheel + " notches");

    // The window in miniature, the cursor where it is over it.
    glm::vec2 window = context.windowSize();
    float aspect = window.x > 0.0f ? window.y / window.x : 9.0f / 16.0f;
    view_->setStyle("screen", "height", std::format("{:.0f}dp", kScreenWidth * aspect));
    std::optional<glm::vec2> pointer = context.input().pointer();
    view_->setClass("cursor", "away", !pointer);
    if (pointer) {
      view_->setStyle("cursor", "left", std::format("{:.1f}dp", pointer->x * kScreenWidth - 5.0f));
      view_->setStyle("cursor", "top", std::format("{:.1f}dp", pointer->y * kScreenWidth * aspect - 5.0f));
      glm::vec2 at = *pointer * window;
      view_->setText("m-position", std::format("{}, {} px", static_cast<int>(at.x), static_cast<int>(at.y)));
    } else {
      view_->setText("m-position", "outside the window");
    }

    if (seconds > 0.0f) {
      float settle = 1.0f - std::exp(-seconds / kSpeedSmoothing);
      velocity_ += (devices.mouseMotion / seconds - velocity_) * settle;
    }
    float speed = glm::length(velocity_);
    view_->setText("m-motion", speed < 5.0f ? std::string("still")
                                           : std::format("{} {} px/s", arrow(velocity_), grouped(std::lround(speed / 10.0f) * 10)));
  }

  void showControllers(const Devices& devices) {
    std::vector<std::uint32_t> ids;
    for (const Controller& controller : devices.controllers) ids.push_back(controller.id);
    if (ids != shownControllers_) {
      shownControllers_ = ids;
      std::string cards;
      for (std::size_t i = 0; i < devices.controllers.size(); ++i) cards += cardMarkup(i, devices.controllers[i]);
      if (cards.empty()) {
        cards = R"(<div class="panel" id="none"><div class="big">No controller connected</div>)"
                R"(<div class="label">Plug one in or turn one on: it shows up here.</div></div>)";
      }
      view_->forget("ctl");
      view_->setMarkup("controllers", cards);
    }
    for (std::size_t i = 0; i < devices.controllers.size(); ++i) {
      const Controller& controller = devices.controllers[i];
      std::string prefix = std::format("ctl{}-", i);
      for (const ButtonSpot& spot : kButtonSpots) view_->setClass(prefix + spot.id, "on", controller.isHeld(spot.button));
      showTrigger(prefix + "lt", controller.leftTrigger);
      showTrigger(prefix + "rt", controller.rightTrigger);
      showStick(prefix + "ls", controller.leftStick, controller.isHeld(ControllerButton::LeftStickPress));
      showStick(prefix + "rs", controller.rightStick, controller.isHeld(ControllerButton::RightStickPress));
      std::string held;
      for (ControllerButton button : controller.held) held += (held.empty() ? "" : " · ") + buttonName(controller, button);
      view_->setText(prefix + "held", held.empty() ? "nothing" : held);
      if (controller.canRumble) {
        view_->setText(prefix + "rumble", rumbleWithTriggers_ ? "Triggers rumble: on" : "Triggers rumble: off");
        view_->setClass(prefix + "rumble", "active", rumbleWithTriggers_);
      }
    }
  }

  void showTrigger(const std::string& id, float value) {
    view_->setStyle(id, "width", std::format("{:.1f}dp", std::clamp(value, 0.0f, 1.0f) * 96.0f));
    view_->setText(id + "-value", std::format("{:.2f}", value));
  }

  void showStick(const std::string& id, glm::vec2 value, bool pressed) {
    view_->setClass(id, "on", pressed);
    // Drawn no further than the circle's edge; the numbers say where it really is.
    glm::vec2 drawn = glm::length(value) > 1.0f ? glm::normalize(value) : value;
    float center = kStickInner * 0.5f;
    view_->setStyle(id + "-dot", "left", std::format("{:.1f}dp", center + drawn.x * center - kDot * 0.5f));
    view_->setStyle(id + "-dot", "top", std::format("{:.1f}dp", center - drawn.y * center - kDot * 0.5f));
    view_->setClass(id + "-dot", "live", glm::length(value) >= kStickDeadZone);
    view_->setText(id + "-values", std::format("x {}  y {}", signedValue(value.x), signedValue(value.y)));
  }

  // While rumbling with the triggers is on, each trigger drives one of the controller's motors:
  // the left the low, heavy one, the right the high, light one.
  void rumble(Input& input, const Devices& devices, float seconds) {
    std::map<std::uint32_t, Rumbling> still;
    for (const Controller& controller : devices.controllers) {
      if (!controller.canRumble) continue;
      auto step = [](float value) { return std::round(std::clamp(value, 0.0f, 1.0f) * 20.0f) / 20.0f; };
      Rumbling wanted{rumbleWithTriggers_ ? step(controller.leftTrigger) : 0.0f, rumbleWithTriggers_ ? step(controller.rightTrigger) : 0.0f};
      auto found = rumbling_.find(controller.id);
      Rumbling sent = found != rumbling_.end() ? found->second : Rumbling{-1.0f, -1.0f};
      sent.age += seconds;
      bool changed = wanted.low != sent.low || wanted.high != sent.high;
      bool steady = (wanted.low > 0.0f || wanted.high > 0.0f) && sent.age > kRumbleRefresh;
      if (changed || steady) {
        input.rumble(controller.id, wanted.low, wanted.high, 2.0f * kRumbleRefresh);
        sent = wanted;
      }
      still[controller.id] = sent;
    }
    rumbling_ = std::move(still);
  }

  struct Rumbling {
    float low = 0.0f;
    float high = 0.0f;
    float age = 0.0f;  // seconds since it was asked for
  };

  ButtonAction quit_{};
  ui::Document* document_ = nullptr;
  std::unique_ptr<View> view_;
  std::array<bool, 256> used_{};
  std::deque<std::string> recent_;
  float upGlow_ = 0.0f, downGlow_ = 0.0f;
  float wheelUp_ = 0.0f, wheelDown_ = 0.0f, wheelLeft_ = 0.0f, wheelRight_ = 0.0f;
  glm::vec2 velocity_{0.0f};
  std::vector<std::uint32_t> shownControllers_{~0u};  // none shown yet, so the first frame draws the list
  bool rumbleWithTriggers_ = false;
  std::map<std::uint32_t, Rumbling> rumbling_;
};

}  // namespace
}  // namespace archipelago::input_tester

ARCHIPELAGO_ISLAND(input, "Input", Tool, archipelago::input_tester::InputTester)
