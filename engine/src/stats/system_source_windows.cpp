// Reads CPU and GPU use from Windows' performance counters (PDH), the same counters Task
// Manager shows. GPU use is per engine (3D, copy, video...) and per process; like Task Manager,
// a GPU's use is that of its busiest engine.

#include "stats/system_monitor.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <cwchar>
#include <format>
#include <map>
#include <string>

namespace archipelago::stats {
namespace {

std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> readArray(PDH_HCOUNTER counter, std::vector<std::byte>& buffer) {
  DWORD bytes = 0, count = 0;
  PDH_STATUS status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, nullptr);
  if (status != PDH_MORE_DATA) return {};
  buffer.resize(bytes);
  auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
  status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, items);
  if (status != ERROR_SUCCESS) return {};
  return {items, items + count};
}

std::uint64_t fileTime(const FILETIME& time) {
  return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

class WindowsSource final : public SystemMonitor::Source {
 public:
  explicit WindowsSource(const GpuIdentity& gpu) {
    if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
      query_ = nullptr;
      return;
    }
    PdhAddEnglishCounterW(query_, L"\\Processor(*)\\% Processor Time", 0, &cpu_);
    PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpu_);
    if (gpu.luid) {
      // Instance names read "pid_1234_luid_0x00000000_0x0000D1C2_phys_0_eng_3_engtype_3D": the
      // LUID's high part, then its low part.
      const auto& b = *gpu.luid;
      std::uint32_t low = b[0] | (b[1] << 8) | (b[2] << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
      std::uint32_t high = b[4] | (b[5] << 8) | (b[6] << 16) | (static_cast<std::uint32_t>(b[7]) << 24);
      luidTag_ = std::format(L"luid_0x{:08X}_0x{:08X}", high, low);
    }
    processTag_ = std::format(L"pid_{}_", GetCurrentProcessId());
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    processors_ = std::max<DWORD>(1, info.dwNumberOfProcessors);
  }

  ~WindowsSource() override {
    if (query_) PdhCloseQuery(query_);
  }

  std::optional<SystemSample> sample() override {
    if (!query_ || PdhCollectQueryData(query_) != ERROR_SUCCESS) return std::nullopt;
    SystemSample sample;

    // CPU: one instance per logical core, numbered, plus "_Total".
    std::map<int, float> cores;
    for (const auto& item : readArray(cpu_, buffer_)) {
      if (item.FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && item.FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
      float value = static_cast<float>(std::clamp(item.FmtValue.doubleValue, 0.0, 100.0));
      if (std::wcscmp(item.szName, L"_Total") == 0) {
        sample.cpuTotal = value;
      } else {
        cores[_wtoi(item.szName)] = value;
      }
    }
    for (const auto& [index, value] : cores) sample.cpuCores.push_back(value);

    // This process's CPU time since the previous sample, as a share of all cores.
    FILETIME created, exited, kernel, user, now;
    GetSystemTimeAsFileTime(&now);
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
      std::uint64_t busy = fileTime(kernel) + fileTime(user);
      std::uint64_t wall = fileTime(now);
      if (lastWall_ && wall > lastWall_) {
        double share = static_cast<double>(busy - lastBusy_) / static_cast<double>((wall - lastWall_) * processors_);
        sample.cpuApp = static_cast<float>(std::clamp(share * 100.0, 0.0, 100.0));
      }
      lastBusy_ = busy;
      lastWall_ = wall;
    }

    // GPU: sum every process's use of each engine of our adapter; the busiest engine is the GPU's use.
    if (!luidTag_.empty()) {
      std::map<std::wstring, double> total, app;
      for (const auto& item : readArray(gpu_, buffer_)) {
        if (item.FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && item.FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
        std::wstring name = item.szName;
        if (name.find(luidTag_) == std::wstring::npos) continue;
        std::size_t engine = name.find(L"_eng_");
        if (engine == std::wstring::npos) continue;
        std::wstring key = name.substr(engine);
        total[key] += item.FmtValue.doubleValue;
        if (name.starts_with(processTag_)) app[key] += item.FmtValue.doubleValue;
      }
      auto busiest = [](const std::map<std::wstring, double>& engines) {
        double most = 0.0;
        for (const auto& [key, value] : engines) most = std::max(most, value);
        return static_cast<float>(std::clamp(most, 0.0, 100.0));
      };
      std::map<std::wstring, double> others = total;
      for (const auto& [key, value] : app) others[key] -= value;
      sample.gpuTotal = busiest(total);
      sample.gpuApp = busiest(app);
      sample.gpuOthers = busiest(others);
    }
    return sample;
  }

 private:
  PDH_HQUERY query_ = nullptr;
  PDH_HCOUNTER cpu_ = nullptr;
  PDH_HCOUNTER gpu_ = nullptr;
  std::wstring luidTag_;
  std::wstring processTag_;
  DWORD processors_ = 1;
  std::uint64_t lastBusy_ = 0;
  std::uint64_t lastWall_ = 0;
  std::vector<std::byte> buffer_;
};

}  // namespace

std::unique_ptr<SystemMonitor::Source> makeSystemSource(GpuIdentity gpu) { return std::make_unique<WindowsSource>(gpu); }

}  // namespace archipelago::stats
