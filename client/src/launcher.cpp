#include "launcher.hpp"

#include "build_contents.hpp"
#include "credits.hpp"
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
#include <limits>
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
#panel { position: absolute; left: 3%; top: 4%; padding: 24dp 28dp; }
#heading { display: flex; flex-direction: row; align-items: center; margin-bottom: 20dp; }
#logo { width: 72dp; height: 72dp; margin-right: 18dp; flex-shrink: 0; }
#title { font-size: 34dp; font-weight: bold; color: #ffffff; }
.kind { font-size: 13dp; font-weight: bold; color: #8fb8e0; margin-top: 14dp; margin-bottom: 6dp; }
#islands { display: flex; flex-direction: row; }
.group { margin-right: 36dp; }
.columns { display: flex; flex-direction: row; }
.column { width: 340dp; margin-right: 8dp; }
.island { font-size: 20dp; padding: 8dp 12dp; margin-bottom: 4dp; color: #c8d2dc; }
.island.selected { background-color: #2b5d8f; color: #ffffff; }
#credits { font-size: 16dp; margin-top: 14dp; }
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
  <div class="island" id="credits">Credits</div>
  <div id="update"></div>
  <div id="status"></div>
  <div id="hint"></div>
</div>
</body>
</rml>
)";

// The credits page: a list on the left, and what's chosen in it on the right, each scrolling.
constexpr const char* kCreditsDocument = R"(
<rml>
<head>
<style>
body { width: 100%; height: 100%; color: #e8edf2; }
#page { position: absolute; left: 3%; top: 4%; right: 3%; bottom: 4%; }
#heading { position: absolute; left: 28dp; top: 24dp; display: flex; flex-direction: row; align-items: center; }
#logo { width: 72dp; height: 72dp; margin-right: 18dp; flex-shrink: 0; }
#title { font-size: 34dp; font-weight: bold; color: #ffffff; }
#byline { font-size: 15dp; color: #c8d2dc; margin-top: 6dp; }
#list { position: absolute; left: 28dp; top: 116dp; bottom: 60dp; width: 330dp; overflow-y: auto; }
#detail { position: absolute; left: 392dp; right: 28dp; top: 116dp; bottom: 60dp; overflow-y: auto; }
.kind { font-size: 13dp; font-weight: bold; color: #8fb8e0; margin-top: 14dp; margin-bottom: 6dp; }
.kind.first { margin-top: 0; }
.entry { font-size: 15dp; padding: 5dp 12dp; margin-right: 14dp; margin-bottom: 2dp; color: #c8d2dc; }
.entry:hover { color: #ffffff; }
.entry.selected { background-color: #2b5d8f; color: #ffffff; }
#detail-name { font-size: 26dp; font-weight: bold; color: #ffffff; }
#detail-body { margin-right: 20dp; padding-bottom: 12dp; }
.credit { margin-top: 16dp; max-width: 760dp; }
.by { font-size: 19dp; color: #ffffff; }
.work { font-size: 13dp; color: #8fb8e0; margin-top: 4dp; }
.gives { font-size: 15dp; color: #c8d2dc; margin-top: 10dp; }
.terms { font-size: 12dp; color: #8893a0; margin-top: 6dp; }
#license { margin-top: 36dp; padding-top: 14dp; border-top: 1dp #26313d; }
.license-heading { font-size: 12dp; font-weight: bold; color: #8893a0; }
.license-name { font-size: 12dp; color: #8893a0; margin-top: 2dp; margin-bottom: 12dp; }
.notice { font-size: 12dp; color: #7d8794; white-space: pre-wrap; }
#footer { position: absolute; left: 28dp; right: 28dp; bottom: 24dp; display: flex; flex-direction: row; align-items: center; }
#back { font-size: 14dp; padding: 5dp 12dp; color: #c8d2dc; background-color: #1c2a38; margin-right: 16dp; }
#back:hover { color: #ffffff; background-color: #2b5d8f; }
#hint { font-size: 12dp; color: #8893a0; }
scrollbarvertical { width: 8dp; }
scrollbarvertical slidertrack { background-color: #141b24; }
scrollbarvertical sliderbar { background-color: #34506e; min-height: 32dp; }
scrollbarvertical sliderbar:hover, scrollbarvertical sliderbar:active { background-color: #4f7aa6; }
scrollbarvertical sliderarrowdec, scrollbarvertical sliderarrowinc { width: 0; height: 0; }
</style>
</head>
<body>
<div id="page">
  <div id="heading">
    <img id="logo" src="logo"/>
    <div><div id="title">Credits</div><div id="byline"></div></div>
  </div>
  <div id="list"></div>
  <div id="detail">
    <div id="detail-name"></div>
    <div id="detail-body"></div>
  </div>
  <div id="footer"><div id="back">‹ Back</div><div id="hint"></div></div>
</div>
</body>
</rml>
)";

// How far a page up or down scrolls the credits' text, and how fast a stick held all the way does.
constexpr float kPageDp = 360.0f;
constexpr float kStickDpPerSecond = 1200.0f;

// The home screen's list holds the islands, by index, then the way to the credits page.
constexpr std::size_t kCreditsItem = std::numeric_limits<std::size_t>::max();

// Text made safe to put in markup.
std::string escape(std::string_view text) {
  std::string out;
  for (char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      default: out += c;
    }
  }
  return out;
}

// A license notice as markup, line for line: an empty line holds a no-break space, or the
// layout would drop it and run paragraphs together.
std::string noticeMarkup(std::string_view text) {
  std::string out;
  for (std::size_t start = 0; start < text.size();) {
    std::size_t end = std::min(text.find('\n', start), text.size());
    std::string_view line = text.substr(start, end - start);
    out += line.empty() ? "&#160;" : escape(line);
    out += '\n';
    start = end + 1;
  }
  return out;
}

// The most islands one column holds before its group spills into another.
constexpr std::size_t kRowsAtMost = 5;

// How long to stay visible waiting for a started island's window to take the front.
constexpr float kHideAfterSeconds = 5.0f;

class Launcher final : public App {
 public:
  void start(AppContext& context) override {
    Input& input = context.input();
    up_ = input.addButton("up", {Key::Up, Key::W, ControllerButton::DpadUp});
    down_ = input.addButton("down", {Key::Down, Key::S, ControllerButton::DpadDown});
    left_ = input.addButton("left", {Key::Left, Key::A, ControllerButton::DpadLeft});
    right_ = input.addButton("right", {Key::Right, Key::D, ControllerButton::DpadRight});
    select_ = input.addButton("select", {Key::Enter, Key::Space, ControllerButton::South});
    quit_ = input.addButton("quit", {Key::Escape, ControllerButton::Back});
    update_ = input.addButton("update", {Key::U, ControllerButton::North});
    back_ = input.addButton("back", {Key::Backspace, ControllerButton::East});
    pageUp_ = input.addButton("page-up", {Key::PageUp, ControllerButton::LeftShoulder});
    pageDown_ = input.addButton("page-down", {Key::PageDown, ControllerButton::RightShoulder});
    scroll_ = input.addAxis2D("scroll", {Stick{ControllerStick::Right, kStickDpPerSecond}});

    context.ui().addImage("logo", {build::window_icon, build::window_icon_size});
    document_ = &context.ui().load(kDocument);
    document_->setText("byline", std::format("by {} · version {}", build::studio(), build::version()));
    if (gSettings.checkForUpdates && !build::updates().empty()) updates_ = std::make_unique<Updates>(std::string(build::updates()));
    document_->setText("title", build::name());
    // Grouped by kind, side by side, games first; each group keeps the build's order, down its
    // columns, as few as hold it in kRowsAtMost rows, and as evenly filled as they can be.
    std::string islands;
    for (auto [kind, heading] : {std::pair{IslandKind::Game, "Games"}, {IslandKind::Demo, "Demos"}, {IslandKind::Tool, "Tools"}}) {
      std::vector<std::size_t> group;
      for (std::size_t i = 0; i < build::islands().size(); ++i) {
        if (build::islands()[i].info.kind == kind) group.push_back(i);
      }
      if (group.empty()) continue;
      std::size_t count = (group.size() + kRowsAtMost - 1) / kRowsAtMost;
      std::size_t rows = (group.size() + count - 1) / count;
      islands += std::format("<div class=\"group\"><div class=\"kind\">{}</div><div class=\"columns\">", heading);
      for (std::size_t first = 0; first < group.size(); first += rows) {
        std::vector<std::size_t>& column = columns_.emplace_back();
        islands += "<div class=\"column\">";
        for (std::size_t i = first; i < std::min(first + rows, group.size()); ++i) {
          islands += std::format("<div class=\"island\" id=\"island-{}\">{}</div>", group[i], build::islands()[group[i]].info.name);
          column.push_back(group[i]);
          order_.push_back(group[i]);
        }
        islands += "</div>";
      }
      islands += "</div></div>";
    }
    document_->setMarkup("islands", islands);
    order_.push_back(kCreditsItem);
    select(order_.front());
    startCredits(context);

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
    if (onCredits_) {
      updateCredits(input);
      return;
    }
    if (input.pressed(quit_)) context.quit();
    std::vector<std::string> clicks = document_->takeClicks();
    if (showUpdate(input) && (input.pressed(update_) || std::ranges::find(clicks, "update") != clicks.end())) {
      updates_->restartIntoUpdate();
      context.quit();
      return;
    }
    // Up and down move through the islands in the order shown, column after column; left and right
    // move to the next column over, at the same row or the nearest below it.
    std::size_t place = static_cast<std::size_t>(std::ranges::find(order_, selected_) - order_.begin());
    if (input.pressed(up_)) select(order_[(place + order_.size() - 1) % order_.size()]);
    if (input.pressed(down_)) select(order_[(place + 1) % order_.size()]);
    if (input.pressed(left_)) besideColumn(columns_.size() - 1);
    if (input.pressed(right_)) besideColumn(1);
    for (const std::string& id : document_->takeHovers()) {
      if (auto index = itemIndex(id)) select(*index);
    }
    std::optional<std::size_t> clicked;
    for (const std::string& id : clicks) {
      if (auto index = itemIndex(id)) clicked = index;
    }
    if (clicked) select(*clicked);
    if (input.pressed(select_) || clicked) {
      if (selected_ == kCreditsItem) {
        showCredits(true);
      } else {
        launch(context, selected_);
      }
    }
    const char* action = selected_ == kCreditsItem ? "open" : "play";
    document_->setText("hint", input.lastDevice() == Device::Controller
                                   ? std::format("D-pad: choose · A: {} · Back: quit", action)
                                   : std::format("Arrows or mouse: choose · Enter or click: {} · Esc: quit", action));
  }

  // Selects the island in the column `step` columns along, wrapping round, at the selected one's row,
  // or the last in a shorter column. From the credits, it does nothing.
  void besideColumn(std::size_t step) {
    for (std::size_t c = 0; c < columns_.size(); ++c) {
      auto at = std::ranges::find(columns_[c], selected_);
      if (at == columns_[c].end()) continue;
      const std::vector<std::size_t>& next = columns_[(c + step) % columns_.size()];
      select(next[std::min(static_cast<std::size_t>(at - columns_[c].begin()), next.size() - 1)]);
      return;
    }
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

  // Fills in the credits page, hidden until it's opened.
  void startCredits(AppContext& context) {
    entries_ = credits::load(build::islands());
    credits_ = &context.ui().load(kCreditsDocument);
    credits_->hide();
    credits_->setText("byline", std::format("Thank you to the people whose work {} is built on.", build::name()));
    std::string list;
    std::string_view group;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
      if (entries_[i].group != group) {
        group = entries_[i].group;
        list += std::format("<div class=\"kind{}\">{}</div>", i == 0 ? " first" : "", escape(group));
      }
      list += std::format("<div class=\"entry\" id=\"credit-{}\">{}</div>", i, escape(entries_[i].name));
    }
    credits_->setMarkup("list", list);
    chooseCredit(0);
  }

  void showCredits(bool show) {
    onCredits_ = show;
    if (show) {
      document_->hide();
      credits_->show();
    } else {
      credits_->hide();
      document_->show();
    }
    credits_->takeClicks();
    document_->takeClicks();
    document_->takeHovers();
  }

  void updateCredits(const Input& input) {
    std::vector<std::string> clicks = credits_->takeClicks();
    credits_->takeHovers();
    if (input.pressed(quit_) || input.pressed(back_) || std::ranges::find(clicks, "back") != clicks.end()) {
      showCredits(false);
      return;
    }
    if (input.pressed(up_)) chooseCredit((credit_ + entries_.size() - 1) % entries_.size());
    if (input.pressed(down_)) chooseCredit((credit_ + 1) % entries_.size());
    for (const std::string& id : clicks) {
      if (auto index = indexAfter(id, "credit-", entries_.size())) chooseCredit(*index);
    }
    float scroll = -input.value(scroll_).y;
    if (input.pressed(pageUp_)) scroll -= kPageDp;
    if (input.pressed(pageDown_)) scroll += kPageDp;
    if (scroll != 0.0f) credits_->scroll("detail", scroll);
    credits_->setText("hint", input.lastDevice() == Device::Controller
                                  ? "D-pad: choose · Right stick, LB, RB: scroll · B: back"
                                  : "↑↓ or click: choose · Wheel, PgUp, PgDn: scroll · Esc: back");
  }

  // Shows the entry at this index on the right, from its top.
  void chooseCredit(std::size_t index) {
    credits_->setClass(std::format("credit-{}", credit_), "selected", false);
    credit_ = index;
    credits_->setClass(std::format("credit-{}", credit_), "selected", true);
    credits_->scrollIntoView(std::format("credit-{}", credit_));
    const credits::Entry& entry = entries_[credit_];
    credits_->setText("detail-name", entry.name);
    std::string body;
    for (const credits::Credit& credit : entry.credits) {
      body += std::format("<div class=\"credit\"><div class=\"by\">{}</div>", escape(credit.by));
      for (const std::string& work : credit.work) body += std::format("<div class=\"work\">{}</div>", escape(work));
      body += std::format("<div class=\"gives\">{}</div>", escape(credit.gives));
      if (!credit.terms.empty()) body += std::format("<div class=\"terms\">{}</div>", escape(credit.terms));
      body += "</div>";
    }
    if (!entry.notice.empty()) {
      // The license's name, unless its notice opens with it.
      std::string name = entry.notice.starts_with(entry.license) ? "" : escape(entry.license);
      body += std::format("<div id=\"license\"><div class=\"license-heading\">License</div><div class=\"license-name\">{}</div>"
                          "<div class=\"notice\">{}</div></div>",
                          name, noticeMarkup(entry.notice));
    }
    credits_->setMarkup("detail-body", body);
    credits_->scroll("detail", -1e6f);  // back to the top
  }

  static std::string name(std::size_t index) { return std::string(build::islands()[index].info.name); }

  // "island-3" -> 3 and "credits" -> kCreditsItem; anything else, or an island out of range, -> nothing.
  static std::optional<std::size_t> itemIndex(std::string_view id) {
    if (id == "credits") return kCreditsItem;
    return indexAfter(id, "island-", build::islands().size());
  }

  // The number after the prefix, below `count`: "credit-3" -> 3. Anything else -> nothing.
  static std::optional<std::size_t> indexAfter(std::string_view id, std::string_view prefix, std::size_t count) {
    if (!id.starts_with(prefix)) return std::nullopt;
    std::size_t index = 0;
    auto [end, error] = std::from_chars(id.data() + prefix.size(), id.data() + id.size(), index);
    if (error != std::errc() || end != id.data() + id.size() || index >= count) return std::nullopt;
    return index;
  }

  static std::string itemId(std::size_t index) { return index == kCreditsItem ? "credits" : std::format("island-{}", index); }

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
    document_->setClass(itemId(selected_), "selected", false);
    selected_ = index;
    document_->setClass(itemId(selected_), "selected", true);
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
  ui::Document* credits_ = nullptr;
  ButtonAction up_{}, down_{}, left_{}, right_{}, select_{}, quit_{}, update_{}, back_{}, pageUp_{}, pageDown_{};
  Axis2DAction scroll_{};
  std::vector<credits::Entry> entries_;
  std::size_t credit_ = 0;  // the entry shown on the credits page
  bool onCredits_ = false;
  std::unique_ptr<Updates> updates_;
  std::vector<std::vector<std::size_t>> columns_;  // the islands' indices, column by column, as shown
  std::vector<std::size_t> order_;  // the home screen's items in the order shown: islands' indices, then kCreditsItem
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
