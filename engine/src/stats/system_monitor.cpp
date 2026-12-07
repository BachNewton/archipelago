#include "stats/system_monitor.hpp"

#include <chrono>

namespace archipelago::stats {

namespace {
constexpr auto kSampleInterval = std::chrono::milliseconds(500);  // as often as Task Manager, about
}

SystemMonitor::SystemMonitor(GpuIdentity gpu) : source_(makeSystemSource(gpu)) {
  thread_ = std::thread([this] { run(); });
}

SystemMonitor::~SystemMonitor() {
  {
    std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

std::optional<SystemSample> SystemMonitor::latest() const {
  std::scoped_lock lock(mutex_);
  return latest_;
}

void SystemMonitor::run() {
  source_->sample();  // the counters measure from here
  std::unique_lock lock(mutex_);
  while (!wake_.wait_for(lock, kSampleInterval, [this] { return stopping_; })) {
    lock.unlock();
    std::optional<SystemSample> sample = source_->sample();
    lock.lock();
    if (sample) latest_ = std::move(sample);
  }
}

}  // namespace archipelago::stats
