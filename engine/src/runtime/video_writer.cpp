#include "runtime/video_writer.hpp"

#include <format>
#include <stdexcept>

#ifdef _WIN32
#define ARCHIPELAGO_POPEN _popen
#define ARCHIPELAGO_PCLOSE _pclose
#else
#define ARCHIPELAGO_POPEN popen
#define ARCHIPELAGO_PCLOSE pclose
#endif

namespace archipelago {

VideoWriter::VideoWriter(const std::filesystem::path& path, std::uint32_t width, std::uint32_t height, int framesPerSecond)
    : width_(width), height_(height) {
  if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
  // Frames arrive as raw RGBA on ffmpeg's input. H.264 needs even sizes, so an odd edge loses a
  // pixel; yuv420p is what players expect.
  std::string command = std::format(
      "ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s {}x{} -r {} -i - -vf \"crop=trunc(iw/2)*2:trunc(ih/2)*2\" "
      "-c:v libx264 -preset medium -crf 18 -pix_fmt yuv420p -movflags +faststart \"{}\"",
      width, height, framesPerSecond, path.string());
#ifdef _WIN32
  ffmpeg_ = ARCHIPELAGO_POPEN(command.c_str(), "wb");
#else
  ffmpeg_ = ARCHIPELAGO_POPEN(command.c_str(), "w");
#endif
  if (!ffmpeg_) throw std::runtime_error("Couldn't start ffmpeg to write the video: is it installed and on the PATH?");
}

VideoWriter::~VideoWriter() {
  if (ffmpeg_) ARCHIPELAGO_PCLOSE(ffmpeg_);
}

void VideoWriter::add(const render::Pixels& frame) {
  if (frame.width != width_ || frame.height != height_) throw std::runtime_error("A video frame came out the wrong size");
  if (std::fwrite(frame.rgba.data(), 1, frame.rgba.size(), ffmpeg_) != frame.rgba.size()) {
    throw std::runtime_error("ffmpeg stopped taking frames: is it installed and on the PATH?");
  }
}

void VideoWriter::finish() {
  int status = ARCHIPELAGO_PCLOSE(ffmpeg_);
  ffmpeg_ = nullptr;
  if (status != 0) throw std::runtime_error("ffmpeg couldn't write the video (it reported " + std::to_string(status) + ")");
}

}  // namespace archipelago
