#include "launcher.hpp"

#include "build_contents.hpp"
#include "updates.hpp"

#include <archipelago/core/log.hpp>
#include <archipelago/core/process.hpp>
#include <archipelago/engine/runtime.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <format>
#include <future>
#include <memory>
#include <optional>
#include <sstream>

namespace archipelago::launcher {
namespace {

using namespace input;

Settings gSettings;

constexpr const char* kDocument = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; color: #e8edf2; }
#panel { position: absolute; left: 8%; top: 18%; width: 520dp; padding: 24dp 28dp; }
#heading { display: flex; flex-direction: row; align-items: center; margin-bottom: 20dp; }
#logo { width: 72dp; height: 72dp; margin-right: 18dp; flex-shrink: 0; }
#title { font-size: 34dp; font-weight: bold; color: #ffffff; }
.kind { font-size: 13dp; font-weight: bold; color: #8fb8e0; margin-top: 14dp; margin-bottom: 6dp; }
.island { font-size: 20dp; padding: 8dp 12dp; margin-bottom: 4dp; color: #c8d2dc; }
.island.selected { background-color: #2b5d8f; color: #ffffff; }
#byline { font-size: 13dp; color: #8893a0; margin-top: 4dp; }
#update { margin-top: 14dp; font-size: 14dp; color: #8893a0; }
#update.current { color: #9fd8b0; }
#update.busy { font-size: 15dp; color: #ffe29a; }
#update.ready { font-size: 15dp; color: #ffe29a; padding: 6dp 10dp; background-color: #3a3220; }
#status { margin-top: 16dp; min-height: 18dp; font-size: 14dp; color: #9fe8d8; }
#status.error { color: #ffb0b0; }
#hint { margin-top: 10dp; font-size: 12dp; color: #8893a0; }
</style>
</head>
<body>
<div id="panel">
  <div id="heading">
    <img id="logo" src="logo"/>
    <div><div id="title"></div><div id="byline"></div></div>
  </div>
  <div id="islands"></div>
  <div id="update"></div>
  <div id="status"></div>
  <div id="hint"></div>
</div>
</body>
</rml>
)";

// How long to stay visible waiting for a started island's window to take the front.
constexpr float kHideAfterSeconds = 5.0f;

class Launcher final : public App {
 public:
  void start(AppContext& context) override {
    Input& input = context.input();
    up_ = input.addButton("up", {Key::Up, Key::W, ControllerButton::DpadUp});
    down_ = input.addButton("down", {Key::Down, Key::S, ControllerButton::DpadDown});
    select_ = input.addButton("select", {Key::Enter, Key::Space, ControllerButton::South});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    update_ = input.addButton("update", {Key::U, ControllerButton::North});

    context.ui().addImage("logo", {build::window_icon, build::window_icon_size});
    document_ = &context.ui().load(kDocument);
    document_->setText("byline", std::format("by {} · version {}", build::studio(), build::version()));
    if (gSettings.checkForUpdates && !build::updates().empty()) updates_ = std::make_unique<Updates>(std::string(build::updates()));
    document_->setText("title", build::name());
    // Grouped by kind, islands first; each group keeps the build's order.
    std::string islands;
    for (auto [kind, heading] : {std::pair{IslandKind::Game, "Games"}, {IslandKind::Demo, "Demos"}, {IslandKind::Tool, "Tools"}}) {
      bool headed = false;
      for (std::size_t i = 0; i < build::islands().size(); ++i) {
        if (build::islands()[i].info.kind != kind) continue;
        if (!headed) islands += std::format("<div class=\"kind\">{}</div>", heading);
        headed = true;
        islands += std::format("<div class=\"island\" id=\"island-{}\">{}</div>", i, build::islands()[i].info.name);
        order_.push_back(i);
      }
    }
    document_->setMarkup("islands", islands);
    select(order_.front());

    for (std::size_t i = 0; i < build::islands().size(); ++i) {
      if (build::islands()[i].info.slug == gSettings.launchAtStart) {
        select(i);
        launch(context, i);
      }
    }
  }

  void update(AppContext& context, float seconds) override {
    if (island_) {
      // Hide once the island's window has the front, so the screen never shows neither.
      if (hidePending_) {
        waited_ += seconds;
        if (!context.windowFocused() || waited_ > kHideAfterSeconds) {
          context.setWindowVisible(false);
          hidePending_ = false;
        }
      }
      if (!island_->finished()) return;
      int exitCode = island_->exitCode();
      island_.reset();
      if (exitCode == kRestartExitCode) {
        launch(context, running_);
        return;
      }
      context.setWindowVisible(true);
      status(exitCode == 0 ? "" : std::format("{} stopped with an error (exit code {}).", name(running_), exitCode), exitCode != 0);
      return;
    }
    if (building_.valid()) {
      if (building_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
      auto [exitCode, output] = building_.get();
      if (exitCode != 0) {
        context.setWindowVisible(true);
        status("The build failed: " + firstError(output), true);
        log::error("The build failed:\n{}", output);
        return;
      }
      startIsland(context, buildingIndex_);
      return;
    }

    Input& input = context.input();
    if (input.pressed(quit_)) context.quit();
    std::vector<std::string> clicks = document_->takeClicks();
    if (showUpdate(input) && (input.pressed(update_) || std::ranges::find(clicks, "update") != clicks.end())) {
      updates_->restartIntoUpdate();
      context.quit();
      return;
    }
    // Up and down move through the islands in the order shown.
    std::size_t place = static_cast<std::size_t>(std::ranges::find(order_, selected_) - order_.begin());
    if (input.pressed(up_)) select(order_[(place + order_.size() - 1) % order_.size()]);
    if (input.pressed(down_)) select(order_[(place + 1) % order_.size()]);
    for (const std::string& id : document_->takeHovers()) {
      if (auto index = islandIndex(id)) select(*index);
    }
    std::optional<std::size_t> clicked;
    for (const std::string& id : clicks) {
      if (auto index = islandIndex(id)) clicked = index;
    }
    if (clicked) select(*clicked);
    if (input.pressed(select_) || clicked) launch(context, selected_);
    document_->setText("hint", input.lastDevice() == Device::Controller ? "D-pad: choose · A: play · Back: quit"
                                                                         : "↑↓ or mouse: choose · Enter or click: play · Esc: quit");
  }

 private:
  // Shows where updating stands: quietly while there's nothing to do, brightly for a new version.
  // Returns whether an update is ready to restart into.
  bool showUpdate(const Input& input) {
    if (!updates_) {
#if defined(ARCHIPELAGO_DEV)
      document_->setText("update", "Development build: doesn't update.");
#endif
      return false;
    }
    bool controller = input.lastDevice() == Device::Controller;
    std::string text;
    const char* look = "";
    Updates::State state = updates_->state();
    switch (state) {
      case Updates::State::Checking:
        text = "Checking for updates…";
        break;
      case Updates::State::UpToDate:
        text = "✓ Up to date";
        look = "current";
        break;
      case Updates::State::Offline:
        text = "Offline: updates are checked once you're connected.";
        break;
      case Updates::State::Failed:
        text = "Couldn't check for updates.";
        break;
      case Updates::State::Downloading:
        text = std::format("Downloading version {}: {}%", updates_->newVersion(), updates_->progress());
        look = "busy";
        break;
      case Updates::State::Ready:
        text = std::format("Version {} is ready. {} to restart into it.", updates_->newVersion(),
                           controller ? "Press Y" : "Press U or click here");
        look = "ready";
        break;
      case Updates::State::NotInstalled:
        text = "Not installed: this copy doesn't update.";
        break;
    }
    document_->setText("update", text);
    for (const char* name : {"current", "busy", "ready"}) document_->setClass("update", name, std::string_view(look) == name);
    return state == Updates::State::Ready;
  }

  static std::string name(std::size_t index) { return std::string(build::islands()[index].info.name); }

  // "island-3" -> 3; anything else, or a number out of range, -> nothing.
  static std::optional<std::size_t> islandIndex(std::string_view id) {
    constexpr std::string_view prefix = "island-";
    if (!id.starts_with(prefix)) return std::nullopt;
    std::size_t index = 0;
    auto [end, error] = std::from_chars(id.data() + prefix.size(), id.data() + id.size(), index);
    if (error != std::errc() || end != id.data() + id.size() || index >= build::islands().size()) return std::nullopt;
    return index;
  }

  // The first line of a build's output that reports an error.
  static std::string firstError(const std::string& output) {
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.find(": error") != std::string::npos || line.find(": fatal error") != std::string::npos ||
          line.find("LNK1") != std::string::npos) {
        std::size_t slash = line.find_last_of("/\\", line.find(": "));
        return slash == std::string::npos ? line : line.substr(slash + 1);
      }
    }
    return "see the console for its output";
  }

  void select(std::size_t index) {
    document_->setClass(std::format("island-{}", selected_), "selected", false);
    selected_ = index;
    document_->setClass(std::format("island-{}", selected_), "selected", true);
  }

  void status(const std::string& text, bool error) {
    document_->setText("status", text);
    document_->setClass("status", "error", error);
  }

  void launch(AppContext& context, std::size_t index) {
    running_ = index;
#if defined(ARCHIPELAGO_DEV)
    // Rebuild first, so the island runs the latest code; nothing to do takes a moment.
    status(std::format("Building {}...", name(index)), false);
    buildingIndex_ = index;
    building_ = std::async(std::launch::async, [] {
      std::string output;
      int exitCode = runCommand({ARCHIPELAGO_CMAKE_COMMAND, "--build", ARCHIPELAGO_BINARY_DIR}, output);
      return std::pair{exitCode, output};
    });
    (void)context;
#else
    startIsland(context, index);
#endif
  }

  void startIsland(AppContext& context, std::size_t index) {
    std::filesystem::path executable = gSettings.islandExecutable;
#if defined(ARCHIPELAGO_DEV)
    // The island runs from a copy, so the app can be rebuilt while it plays.
    std::filesystem::path copy = executable.parent_path() / "island" / executable.filename();
    std::error_code error;
    std::filesystem::create_directories(copy.parent_path(), error);
    std::filesystem::copy_file(executable, copy, std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
      context.setWindowVisible(true);
      status("Couldn't copy the island to start it: " + error.message(), true);
      return;
    }
    executable = copy;
#endif
    std::vector<std::string> arguments{executable.string(), "--island", std::string(build::islands()[index].info.slug),
                                       "--return-focus-to", std::to_string(currentProcessId())};
    arguments.insert(arguments.end(), gSettings.islandArguments.begin(), gSettings.islandArguments.end());
    try {
      island_ = std::make_unique<Process>(arguments);
      allowToTakeFocus(island_->id());
      status("", false);
      hidePending_ = true;
      waited_ = 0.0f;
    } catch (const std::exception& error) {
      context.setWindowVisible(true);
      status(error.what(), true);
    }
  }

  ui::Document* document_ = nullptr;
  ButtonAction up_{}, down_{}, select_{}, quit_{}, update_{};
  std::unique_ptr<Updates> updates_;
  std::vector<std::size_t> order_;  // the islands' indices, in the order shown
  std::size_t selected_ = 0;
  std::size_t running_ = 0;
  std::size_t buildingIndex_ = 0;
  std::unique_ptr<Process> island_;
  std::future<std::pair<int, std::string>> building_;
  bool hidePending_ = false;
  float waited_ = 0.0f;
};

}  // namespace

std::unique_ptr<App> create(Settings settings) {
  gSettings = std::move(settings);
  return std::make_unique<Launcher>();
}

}  // namespace archipelago::launcher
