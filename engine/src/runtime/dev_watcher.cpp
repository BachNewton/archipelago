#include "runtime/dev_watcher.hpp"

#include <archipelago/core/process.hpp>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace archipelago {
namespace {

using Times = std::map<std::filesystem::path, std::filesystem::file_time_type>;

constexpr auto kPollInterval = std::chrono::milliseconds(100);

// The modification times of the files under `folder` that `wanted` accepts.
template <class Wanted>
Times scan(const std::filesystem::path& folder, Wanted wanted) {
  Times times;
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(folder, error); !error && it != std::filesystem::recursive_directory_iterator();
       it.increment(error)) {
    if (it->is_regular_file(error) && wanted(it->path())) times[it->path()] = it->last_write_time(error);
  }
  return times;
}

std::vector<std::filesystem::path> changed(const Times& before, const Times& after) {
  std::vector<std::filesystem::path> paths;
  for (const auto& [path, time] : after) {
    auto old = before.find(path);
    if (old == before.end() || old->second != time) paths.push_back(path);
  }
  return paths;
}

std::chrono::system_clock::time_point savedAt(std::filesystem::file_time_type time) {
  return std::chrono::clock_cast<std::chrono::system_clock>(time);
}

}  // namespace

std::string firstError(const std::string& output) {
  std::istringstream lines(output);
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    bool isError = line.find(": error") != std::string::npos || line.find(": fatal error") != std::string::npos ||
                   line.find("error[") != std::string::npos || line.find("LNK1") != std::string::npos;
    if (!isError) continue;
    std::size_t slash = line.find_last_of("/\\", line.find(": "));
    return slash == std::string::npos ? line : line.substr(slash + 1);
  }
  std::string tail = output.substr(output.size() > 300 ? output.size() - 300 : 0);
  return tail.empty() ? "it failed without saying why" : tail;
}

DevWatcher::DevWatcher(std::filesystem::path islandFolder, std::filesystem::path shaderFolder)
    : islandFolder_(std::move(islandFolder)), shaderFolder_(std::move(shaderFolder)) {
  thread_ = std::thread([this] { run(); });
}

DevWatcher::~DevWatcher() {
  {
    std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

std::vector<DevEvent> DevWatcher::poll() {
  std::scoped_lock lock(mutex_);
  return std::exchange(events_, {});
}

void DevWatcher::push(DevEvent event) {
  std::scoped_lock lock(mutex_);
  events_.push_back(std::move(event));
}

void DevWatcher::run() {
  auto isTuning = [](const std::filesystem::path& path) { return path.filename() == "tuning.toml"; };
  auto isShader = [](const std::filesystem::path& path) { return path.extension() == ".slang"; };
  Times tuning = islandFolder_.empty() ? Times{} : scan(islandFolder_, isTuning);
  Times shaders = scan(shaderFolder_, isShader);

  std::unique_lock lock(mutex_);
  while (!wake_.wait_for(lock, kPollInterval, [this] { return stopping_; })) {
    lock.unlock();
    if (!islandFolder_.empty()) {
      Times now = scan(islandFolder_, isTuning);
      for (const auto& path : changed(tuning, now)) push({DevEvent::Kind::TuningChanged, {}, {}, {}, savedAt(now[path])});
      tuning = std::move(now);
    }
    Times now = scan(shaderFolder_, isShader);
    // A shared file, included by shaders rather than one itself, recompiles every shader.
    std::map<std::filesystem::path, std::chrono::system_clock::time_point> toCompile;
    for (const auto& shader : changed(shaders, now)) {
      auto saved = savedAt(now[shader]);
      if (isShaderItself(shader)) {
        toCompile[shader] = saved;
      } else {
        for (const auto& [path, time] : now) {
          if (isShaderItself(path)) toCompile[path] = saved;
        }
      }
    }
    for (const auto& [shader, saved] : toCompile) compileShader(shader, saved);
    shaders = std::move(now);
    lock.lock();
  }
}

// Whether a shader file is a shader of its own, with entry points, rather than one shaders include.
bool DevWatcher::isShaderItself(const std::filesystem::path& path) {
  std::ifstream file(path);
  std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  return text.find("[shader(") != std::string::npos;
}

void DevWatcher::compileShader(const std::filesystem::path& shader, std::chrono::system_clock::time_point saved) {
  std::string name = shader.stem().string();
  std::filesystem::path output = std::filesystem::path(ARCHIPELAGO_BINARY_DIR) / "dev-shaders" / (name + ".spv");
  std::filesystem::create_directories(output.parent_path());
  std::string log;
  int exitCode = runCommand({ARCHIPELAGO_SLANGC, shader.string(), "-target", "spirv", "-fvk-use-entrypoint-name", "-O2", "-o", output.string()}, log);
  if (exitCode != 0) {
    push({DevEvent::Kind::ShaderFailed, name, firstError(log), {}, saved});
    return;
  }
  std::ifstream file(output, std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::vector<std::uint32_t> spirv(bytes.size() / 4);
  std::memcpy(spirv.data(), bytes.data(), spirv.size() * 4);
  push({DevEvent::Kind::ShaderCompiled, name, {}, std::move(spirv), saved});
}

}  // namespace archipelago
