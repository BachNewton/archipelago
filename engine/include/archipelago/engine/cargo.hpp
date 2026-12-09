#pragma once

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace archipelago {

// An island's files too big for git: listed in its downloads.toml, kept on Cloudflare, and
// downloaded the first time the island is opened, before it starts. scripts/cargo.mjs uploads them
// from the island's downloads/ folder and writes the list.
class Cargo {
 public:
  struct File {
    std::string path;    // as the list names it, such as "Exo Gray.fbx"
    std::string sha256;  // of its contents, in hex: its name on Cloudflare and in the cache
    std::uint64_t size = 0;
    std::filesystem::path location;  // where it is on disk; empty until it's there
  };

  Cargo() = default;
  explicit Cargo(std::vector<File> files) : files_(std::move(files)) {}

  // Where a listed file is on disk, by the path the list gives it. Every listed file is there
  // by the time the island starts.
  const std::filesystem::path& path(std::string_view listed) const {
    for (const File& file : files_) {
      if (file.path == listed) return file.location;
    }
    throw std::runtime_error("\"" + std::string(listed) + "\" isn't in the island's downloads.toml.");
  }

  const std::vector<File>& files() const { return files_; }
  std::vector<File>& files() { return files_; }

 private:
  std::vector<File> files_;
};

}  // namespace archipelago
