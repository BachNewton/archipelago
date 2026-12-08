#pragma once

#include "render/renderer.hpp"

#include <cstdio>
#include <filesystem>

namespace archipelago {

// Writes frames to a video file through ffmpeg, which must be on the PATH: H.264 in an MP4,
// which plays nearly anywhere.
class VideoWriter {
 public:
  VideoWriter(const std::filesystem::path& path, std::uint32_t width, std::uint32_t height, int framesPerSecond);
  ~VideoWriter();
  VideoWriter(const VideoWriter&) = delete;
  VideoWriter& operator=(const VideoWriter&) = delete;

  void add(const render::Pixels& frame);
  // Finishes the file; throws if ffmpeg failed.
  void finish();

 private:
  std::FILE* ffmpeg_ = nullptr;
  std::uint32_t width_;
  std::uint32_t height_;
};

}  // namespace archipelago
