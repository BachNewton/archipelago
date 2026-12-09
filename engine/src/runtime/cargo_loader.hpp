#pragma once

#include <archipelago/engine/cargo.hpp>
#include <archipelago/engine/island.hpp>
#include <archipelago/engine/runtime.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace archipelago {

// The island's downloads.toml, with each file found where it already is on disk: its downloads/
// folder in a development build (the files scripts/cargo.mjs uploads), or else the cache, where
// each file is named by its hash. Files in neither have no location yet.
Cargo findCargo(const IslandFiles& files, const CargoOptions& options);

// Downloads every file of the cargo that has no location yet, on a thread of its own, checking
// each against its hash before it goes in the cache. A failed download is tried again every few
// seconds until it works or this is destroyed.
class CargoDownload {
 public:
  struct Progress {
    std::uint64_t done = 0;   // bytes downloaded, of all the missing files
    std::uint64_t total = 0;  // bytes of all the missing files
    std::string problem;      // why the last try failed, until the next one starts
    int retryIn = 0;          // seconds until the next try, while there's a problem
    bool finished = false;    // every file is on disk
  };

  CargoDownload(Cargo& cargo, const CargoOptions& options);
  ~CargoDownload();
  CargoDownload(const CargoDownload&) = delete;
  CargoDownload& operator=(const CargoDownload&) = delete;

  Progress progress() const;

 private:
  void run();
  // Downloads one file into the cache; returns why it failed, or nothing.
  std::string download(Cargo::File& file);

  Cargo& cargo_;
  CargoOptions options_;
  std::atomic<std::uint64_t> done_{0};
  std::uint64_t total_ = 0;
  std::atomic<bool> stopping_{false};
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::string problem_;
  int retryIn_ = 0;
  bool finished_ = false;
  std::thread thread_;
};

}  // namespace archipelago
