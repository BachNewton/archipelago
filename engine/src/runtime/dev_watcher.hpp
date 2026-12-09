#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace archipelago {

// Something the watcher noticed, for the running island to act on.
struct DevEvent {
  enum class Kind { ShaderCompiled, ShaderFailed, TuningChanged };
  Kind kind;
  std::string name;     // the shader's name, for shader events
  std::string message;  // the first error, for failures
  std::vector<std::uint32_t> spirv;
  std::chrono::system_clock::time_point savedAt;  // when the file was saved
};

// In a development build, watches the engine's shaders and the island's tuning file on a background
// thread, so a saved change shows in the running island without a restart.
class DevWatcher {
 public:
  DevWatcher(std::filesystem::path islandFolder, std::filesystem::path shaderFolder);
  ~DevWatcher();
  DevWatcher(const DevWatcher&) = delete;
  DevWatcher& operator=(const DevWatcher&) = delete;

  // The events since the previous call.
  std::vector<DevEvent> poll();

 private:
  void run();
  void push(DevEvent event);
  void compileShader(const std::filesystem::path& shader, std::chrono::system_clock::time_point savedAt);
  static bool isShaderItself(const std::filesystem::path& path);

  std::filesystem::path islandFolder_;
  std::filesystem::path shaderFolder_;
  std::mutex mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  std::vector<DevEvent> events_;
  std::thread thread_;
};

// The first line of a compiler's output that reports an error, shortened to the file's name.
std::string firstError(const std::string& output);

}  // namespace archipelago
