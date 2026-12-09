#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace Velopack {
class UpdateManager;
struct UpdateInfo;
}  // namespace Velopack

namespace archipelago {

// Keeps an installed app up to date, only while the launcher is open: nothing runs when the app
// is closed. On creation it checks the build's GitHub releases, on a thread of its own so the
// launcher never waits for the network, and downloads any newer version; restartIntoUpdate()
// then applies it when the player chooses. With no connection it tries again every half minute,
// until it gets through or the launcher closes. A copy Velopack didn't install (a development
// build) doesn't update.
class Updates {
 public:
  enum class State { NotInstalled, Checking, UpToDate, Offline, Downloading, Ready, Failed };

  explicit Updates(std::string repository);
  ~Updates();
  Updates(const Updates&) = delete;
  Updates& operator=(const Updates&) = delete;

  State state() const;
  std::string newVersion() const;  // the version being downloaded or ready
  int progress() const;            // download progress, 0 to 100
  std::string problem() const;     // what went wrong, when Failed

  // Starts the updater, which waits for this program to quit, applies the update and starts the
  // new version. Call only when Ready, then quit.
  void restartIntoUpdate();

 private:
  void run(std::string repository);
  // Checks once. Returns false when there was no connection, to try again.
  bool check(const std::string& repository);

  mutable std::mutex mutex_;
  State state_ = State::Checking;
  std::string newVersion_;
  int progress_ = 0;
  std::string problem_;
  bool stopping_ = false;
  std::condition_variable stop_;
  std::unique_ptr<Velopack::UpdateManager> manager_;
  std::unique_ptr<Velopack::UpdateInfo> update_;
  std::thread thread_;
};

}  // namespace archipelago
