#include "runtime/video_writer.hpp"

#include <stdexcept>
#include <string>

namespace archipelago {

VideoWriter::VideoWriter(const std::filesystem::path& path, std::uint32_t width, std::uint32_t height, int framesPerSecond)
    : width_(width), height_(height) {
  if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
  // Frames arrive as raw RGBA on ffmpeg's input. H.264 needs even sizes, so an odd edge loses a
  // pixel; yuv420p is what players expect.
  try {
    ffmpeg_ = std::make_unique<Feed>(std::vector<std::string>{
        "ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgba", "-s",
        std::to_string(width) + "x" + std::to_string(height), "-r", std::to_string(framesPerSecond), "-i", "-", "-vf",
        "crop=trunc(iw/2)*2:trunc(ih/2)*2", "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p",
        "-movflags", "+faststart", path.string()});
  } catch (const std::exception&) {
    throw std::runtime_error("Couldn't start ffmpeg to write the video: is it installed and on the PATH?");
  }
}

VideoWriter::~VideoWriter() = default;

void VideoWriter::add(const render::Pixels& frame) {
  if (frame.width != width_ || frame.height != height_) throw std::runtime_error("A video frame came out the wrong size");
  if (!ffmpeg_->write(frame.rgba.data(), frame.rgba.size())) throw std::runtime_error("ffmpeg stopped taking frames");
}

void VideoWriter::finish() {
  int status = ffmpeg_->finish();
  if (status != 0) throw std::runtime_error("ffmpeg couldn't write the video (it reported " + std::to_string(status) + ")");
}

}  // namespace archipelago
