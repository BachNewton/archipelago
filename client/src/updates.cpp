#include "updates.hpp"

#include <archipelago/core/log.hpp>

#include <Velopack.hpp>

namespace archipelago {

Updates::Updates(std::string repository) {
  thread_ = std::thread([this, repository = std::move(repository)] { run(repository); });
}

Updates::~Updates() {
  if (thread_.joinable()) thread_.join();
}

void Updates::run(std::string repository) {
  try {
    auto manager = std::make_unique<Velopack::UpdateManager>(std::make_unique<Velopack::GithubSource>(repository));
    std::optional<Velopack::UpdateInfo> update = manager->CheckForUpdates();
    if (!update) {
      std::scoped_lock lock(mutex_);
      manager_ = std::move(manager);
      state_ = State::UpToDate;
      return;
    }
    {
      std::scoped_lock lock(mutex_);
      newVersion_ = update->TargetFullRelease.Version;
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
  } catch (const std::exception& error) {
    std::scoped_lock lock(mutex_);
    std::string what = error.what();
    // Velopack refuses to work in a copy it didn't install, as a development build is.
    bool notInstalled = what.find("not installed") != std::string::npos || what.find("NotInstalled") != std::string::npos ||
                        what.find("locate") != std::string::npos;
    state_ = notInstalled ? State::NotInstalled : State::Failed;
    problem_ = what;
    if (!notInstalled) log::warn("Checking for updates failed: {}", what);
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
