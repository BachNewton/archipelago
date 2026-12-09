#include "runtime/cargo_loader.hpp"

#include <archipelago/core/log.hpp>

#include <curl/curl.h>
#include <picosha2.h>
#include <toml++/toml.hpp>

#include <chrono>
#include <format>
#include <fstream>
#include <stdexcept>
#include <system_error>

namespace archipelago {
namespace fs = std::filesystem;

namespace {

constexpr int kRetrySeconds = 5;

std::vector<Cargo::File> readList(std::string_view text) {
  std::vector<Cargo::File> files;
  if (text.empty()) return files;
  toml::table table;
  try {
    table = toml::parse(text, "downloads.toml");
  } catch (const toml::parse_error& error) {
    throw std::runtime_error(std::format("downloads.toml: {}", error.description()));
  }
  const toml::array* list = table["file"].as_array();
  if (!list) return files;
  for (const toml::node& node : *list) {
    const toml::table* entry = node.as_table();
    auto path = entry ? (*entry)["path"].value<std::string>() : std::nullopt;
    auto sha256 = entry ? (*entry)["sha256"].value<std::string>() : std::nullopt;
    auto size = entry ? (*entry)["size"].value<std::int64_t>() : std::nullopt;
    if (!path || !sha256 || sha256->size() != 64 || !size || *size < 0) {
      throw std::runtime_error("downloads.toml: every [[file]] needs a path, a sha256 and a size.");
    }
    files.push_back({*path, *sha256, static_cast<std::uint64_t>(*size), {}});
  }
  return files;
}

bool hasSize(const fs::path& path, std::uint64_t size) {
  std::error_code error;
  return fs::is_regular_file(path, error) && fs::file_size(path, error) == size;
}

// What a transfer writes into, and how far it has got.
struct Transfer {
  std::ofstream out;
  picosha2::hash256_one_by_one hash;
  std::atomic<std::uint64_t>& done;
  const std::atomic<bool>& stopping;
};

std::size_t write(char* data, std::size_t, std::size_t count, void* user) {
  auto& transfer = *static_cast<Transfer*>(user);
  transfer.out.write(data, static_cast<std::streamsize>(count));
  transfer.hash.process(data, data + count);
  transfer.done += count;
  return transfer.out ? count : 0;
}

// Called as the transfer goes; a nonzero return stops it.
int keepGoing(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
  return static_cast<Transfer*>(user)->stopping ? 1 : 0;
}

}  // namespace

Cargo findCargo(const IslandFiles& files, const CargoOptions& options) {
  Cargo cargo(readList(files.downloads));
  for (Cargo::File& file : cargo.files()) {
    if (!files.folder.empty()) {
      fs::path local = fs::path(files.folder) / "downloads" / fs::path(std::u8string(file.path.begin(), file.path.end()));
      if (fs::exists(local)) {
        if (!hasSize(local, file.size)) {
          log::warn("downloads/{} isn't the file downloads.toml lists: run scripts/cargo.mjs to upload it.", file.path);
        }
        file.location = local;
        continue;
      }
    }
    fs::path cached = options.cache / file.sha256;
    if (hasSize(cached, file.size)) file.location = cached;
  }
  return cargo;
}

CargoDownload::CargoDownload(Cargo& cargo, const CargoOptions& options) : cargo_(cargo), options_(options) {
  for (const Cargo::File& file : cargo_.files()) {
    if (file.location.empty()) total_ += file.size;
  }
  static const bool initialized = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
  if (!initialized) throw std::runtime_error("Downloading can't start: curl didn't initialize.");
  thread_ = std::thread([this] { run(); });
}

CargoDownload::~CargoDownload() {
  stopping_ = true;
  wake_.notify_all();
  thread_.join();
}

CargoDownload::Progress CargoDownload::progress() const {
  std::lock_guard lock(mutex_);
  return {done_, total_, problem_, retryIn_, finished_};
}

void CargoDownload::run() {
  for (Cargo::File& file : cargo_.files()) {
    if (!file.location.empty()) continue;
    std::uint64_t before = done_;
    while (!stopping_) {
      std::string problem = download(file);
      if (problem.empty()) break;
      if (stopping_) return;
      log::warn("Downloading {}: {}", file.path, problem);
      done_ = before;
      std::unique_lock lock(mutex_);
      problem_ = problem;
      for (retryIn_ = kRetrySeconds; retryIn_ > 0 && !stopping_; --retryIn_) {
        wake_.wait_for(lock, std::chrono::seconds(1), [this] { return stopping_.load(); });
      }
      problem_.clear();
    }
    if (stopping_) return;
  }
  std::lock_guard lock(mutex_);
  finished_ = true;
}

std::string CargoDownload::download(Cargo::File& file) {
  std::error_code error;
  fs::create_directories(options_.cache, error);
  if (error) return std::format("can't make the folder {}: {}", options_.cache.string(), error.message());
  fs::path part = options_.cache / (file.sha256 + ".part");
  fs::path target = options_.cache / file.sha256;

  Transfer transfer{std::ofstream(part, std::ios::binary | std::ios::trunc), {}, done_, stopping_};
  if (!transfer.out) return std::format("can't write {}", part.string());

  std::string url = options_.address + "/cargo/" + file.sha256;
  char message[CURL_ERROR_SIZE] = {};
  CURL* curl = curl_easy_init();
  if (!curl) return "curl couldn't start a transfer";
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
  // A connection that stalls for 30 seconds has failed.
  curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
  curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
  curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, keepGoing);
  curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
  CURLcode result = curl_easy_perform(curl);
  curl_easy_cleanup(curl);
  transfer.out.close();

  auto fail = [&](std::string why) {
    fs::remove(part, error);
    return why;
  };
  if (result != CURLE_OK) return fail(message[0] ? message : curl_easy_strerror(result));
  transfer.hash.finish();
  if (picosha2::get_hash_hex_string(transfer.hash) != file.sha256 || !hasSize(part, file.size)) {
    return fail("what arrived isn't the file the list names");
  }
  fs::rename(part, target, error);
  if (error) return fail(std::format("can't keep it in {}: {}", target.string(), error.message()));
  file.location = target;
  log::info("Downloaded {} ({:.1f} MB)", file.path, static_cast<double>(file.size) / 1e6);
  return {};
}

}  // namespace archipelago
