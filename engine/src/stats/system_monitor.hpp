#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace archipelago::stats {

// What the machine is doing, as percentages (0-100). The machine is shared, so each total comes
// with the app's own share of it where the system reports one.
struct SystemSample {
  std::vector<float> cpuCores;  // each logical core, everything running on it
  float cpuTotal = 0.0f;
  float cpuApp = 0.0f;          // this app, as a share of the whole CPU
  std::optional<float> gpuTotal;
  std::optional<float> gpuApp;
  std::optional<float> gpuOthers;  // everything but this app, where the system reports each process
};

struct GpuIdentity {
  std::uint32_t vendorId = 0;
  std::optional<std::array<std::uint8_t, 8>> luid;  // Windows' adapter identifier
};

// Samples the machine's CPU and GPU use on a background thread, a few times a second, so that
// reading the operating system's counters never holds up a frame.
class SystemMonitor {
 public:
  explicit SystemMonitor(GpuIdentity gpu);
  ~SystemMonitor();
  SystemMonitor(const SystemMonitor&) = delete;
  SystemMonitor& operator=(const SystemMonitor&) = delete;

  // The most recent sample; empty until the first one is ready.
  std::optional<SystemSample> latest() const;

  // The platform's way of reading the counters. Each call returns usage since the previous one.
  class Source {
   public:
    virtual ~Source() = default;
    virtual std::optional<SystemSample> sample() = 0;
  };

 private:
  void run();

  std::unique_ptr<Source> source_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  std::optional<SystemSample> latest_;
  std::thread thread_;
};

// Defined per platform.
std::unique_ptr<SystemMonitor::Source> makeSystemSource(GpuIdentity gpu);

}  // namespace archipelago::stats
