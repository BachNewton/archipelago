#include "updates.hpp"

#include <archipelago/core/log.hpp>

#include <Velopack.hpp>

#include <chrono>

namespace archipelago {

Updates::Updates(std::string repository) {
  thread_ = std::thread([this, repository = std::move(repository)] { run(repository); });
}

Updates::~Updates() {
  {
    std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  stop_.notify_all();
  if (thread_.joinable()) thread_.join();
}

// How long to wait before trying again with no connection.
constexpr std::chrono::seconds kRetryAfter{30};

void Updates::run(std::string repository) {
  while (!check(repository)) {
    std::unique_lock lock(mutex_);
    if (stop_.wait_for(lock, kRetryAfter, [this] { return stopping_; })) return;
  }
}

bool Updates::check(const std::string& repository) {
  try {
    auto manager = std::make_unique<Velopack::UpdateManager>(std::make_unique<Velopack::GithubSource>(repository));
    std::optional<Velopack::UpdateInfo> update = manager->CheckForUpdates();
    if (!update) {
      std::scoped_lock lock(mutex_);
      manager_ = std::move(manager);
      state_ = State::UpToDate;
      return true;
    }
    {
      std::scoped_lock lock(mutex_);
      newVersion_ = update->TargetFullRelease.Version;
      progress_ = 0;
      state_ = State::Downloading;
    }
    manager->DownloadUpdates(*update, [](void* self, std::size_t percent) {
      auto* updates = static_cast<Updates*>(self);
      std::scoped_lock lock(updates->mutex_);
      updates->progress_ = static_cast<int>(percent);
    }, this);
    std::scoped_lock lock(mutex_);
    manager_ = std::move(manager);
    update_ = std::make_unique<Velopack::UpdateInfo>(*update);
    state_ = State::Ready;
    log::info("Update {} downloaded and ready.", newVersion_);
    return true;
  } catch (const std::exception& error) {
    std::scoped_lock lock(mutex_);
    std::string what = error.what();
    problem_ = what;
    // Velopack refuses to work in a copy it didn't install, as a development build is.
    if (what.find("not installed") != std::string::npos || what.find("NotInstalled") != std::string::npos ||
        what.find("locate") != std::string::npos) {
      state_ = State::NotInstalled;
      return true;
    }
    // Velopack reports a request that never reached GitHub as a network error, and one GitHub
    // refused (such as for asking too often) as an HTTP error.
    if (what.find("Network error") != std::string::npos) {
      if (state_ != State::Offline) log::info("No connection to check for updates: {}", what);
      state_ = State::Offline;
      return false;
    }
    state_ = State::Failed;
    log::warn("Checking for updates failed: {}", what);
    return true;
  }
}

Updates::State Updates::state() const {
  std::scoped_lock lock(mutex_);
  return state_;
}

std::string Updates::newVersion() const {
  std::scoped_lock lock(mutex_);
  return newVersion_;
}

int Updates::progress() const {
  std::scoped_lock lock(mutex_);
  return progress_;
}

std::string Updates::problem() const {
  std::scoped_lock lock(mutex_);
  return problem_;
}

void Updates::restartIntoUpdate() {
  std::scoped_lock lock(mutex_);
  if (state_ != State::Ready) return;
  // Silent: applying takes about a second, and the updater's progress window would only flash by
  // with a system sound. A failed apply leaves the old version, which offers the update again.
  manager_->WaitExitThenApplyUpdates(*update_, true, true);
}

}  // namespace archipelago
