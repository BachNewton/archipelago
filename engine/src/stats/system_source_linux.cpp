// Reads CPU use from /proc/stat and /proc/self/stat. GPU use comes from the kernel's amdgpu
// driver (gpu_busy_percent) for AMD GPUs; other GPUs report none. The app's own GPU share isn't
// read on Linux.

#include "stats/system_monitor.hpp"

#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace archipelago::stats {
namespace {

struct CpuTimes {
  unsigned long long busy = 0;
  unsigned long long total = 0;
};

std::vector<CpuTimes> readCpuTimes() {
  std::ifstream stat("/proc/stat");
  std::vector<CpuTimes> times;  // [0] is all cores together, then each core
  std::string line;
  while (std::getline(stat, line) && line.starts_with("cpu")) {
    std::istringstream fields(line.substr(line.find(' ')));
    unsigned long long user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    fields >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal;
    CpuTimes t;
    t.busy = user + nice + system + irq + softirq + steal;
    t.total = t.busy + idle + iowait;
    times.push_back(t);
  }
  return times;
}

unsigned long long readProcessTicks() {
  std::ifstream stat("/proc/self/stat");
  std::string content((std::istreambuf_iterator<char>(stat)), std::istreambuf_iterator<char>());
  std::size_t end = content.rfind(')');  // the process name may hold spaces; fields follow it
  if (end == std::string::npos) return 0;
  std::istringstream fields(content.substr(end + 2));
  std::string field;
  unsigned long long utime = 0, stime = 0;
  for (int i = 3; i <= 15 && fields >> field; ++i) {
    if (i == 14) utime = std::stoull(field);
    if (i == 15) stime = std::stoull(field);
  }
  return utime + stime;
}

float percent(unsigned long long part, unsigned long long whole) {
  return whole == 0 ? 0.0f : std::clamp(100.0f * static_cast<float>(part) / static_cast<float>(whole), 0.0f, 100.0f);
}

class LinuxSource final : public SystemMonitor::Source {
 public:
  explicit LinuxSource(const GpuIdentity& gpu) {
    // The first DRM card from the same vendor that reports how busy it is.
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/drm", error)) {
      std::filesystem::path device = entry.path() / "device";
      std::ifstream vendorFile(device / "vendor");
      unsigned int vendor = 0;
      if (!(vendorFile >> std::hex >> vendor) || vendor != gpu.vendorId) continue;
      if (std::filesystem::exists(device / "gpu_busy_percent", error)) {
        busyFile_ = device / "gpu_busy_percent";
        break;
      }
    }
  }

  std::optional<SystemSample> sample() override {
    SystemSample sample;
    std::vector<CpuTimes> now = readCpuTimes();
    unsigned long long processTicks = readProcessTicks();
    if (!last_.empty() && last_.size() == now.size()) {
      for (std::size_t i = 0; i < now.size(); ++i) {
        float value = percent(now[i].busy - last_[i].busy, now[i].total - last_[i].total);
        if (i == 0) {
          sample.cpuTotal = value;
        } else {
          sample.cpuCores.push_back(value);
        }
      }
      // /proc/stat's first line adds up every core, so the process's share is of the same whole.
      sample.cpuApp = percent(processTicks - lastProcessTicks_, now[0].total - last_[0].total);
    }
    last_ = now;
    lastProcessTicks_ = processTicks;

    if (!busyFile_.empty()) {
      std::ifstream busy(busyFile_);
      float value = 0.0f;
      if (busy >> value) sample.gpuTotal = value;
    }
    return sample;
  }

 private:
  std::filesystem::path busyFile_;
  std::vector<CpuTimes> last_;
  unsigned long long lastProcessTicks_ = 0;
};

}  // namespace

std::unique_ptr<SystemMonitor::Source> makeSystemSource(GpuIdentity gpu) { return std::make_unique<LinuxSource>(gpu); }

}  // namespace archipelago::stats
