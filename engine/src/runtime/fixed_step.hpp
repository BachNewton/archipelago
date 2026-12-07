#pragma once

#include <algorithm>
#include <cmath>

namespace archipelago {

// Runs the simulation at a fixed rate whatever the frame rate. Each displayed frame advances the
// clock; it says how many simulation steps are due, and how far the displayed moment lies
// between the previous step and the latest, so drawing can blend the two and motion stays even.
class FixedStepClock {
 public:
  explicit FixedStepClock(float stepSeconds) : step_(stepSeconds) {}

  // Advances by one displayed frame and returns the number of steps to run now.
  int advance(float frameSeconds) {
    unsimulated_ += std::min(frameSeconds, kLongestFrameSeconds);
    int steps = 0;
    while (unsimulated_ >= step_) {
      unsimulated_ -= step_;
      ++steps;
    }
    return steps;
  }

  float blend() const { return static_cast<float>(unsimulated_ / step_); }
  float stepSeconds() const { return step_; }

 private:
  static constexpr float kLongestFrameSeconds = 0.25f;  // after a stall, catch up at most this much

  float step_;
  double unsimulated_ = 0.0;
};

// Measured frame times wobble even when the display shows frames at a steady interval, and
// fed to the simulation that wobble becomes uneven motion. While frames keep in step with the
// display, this turns each measurement into a whole number of display intervals, carrying the
// leftover into the next frame so no time is lost. Frames out of step with it (no vsync, or a
// stall) pass through as measured.
class FrameTimeSmoother {
 public:
  float next(float measuredSeconds, float displayInterval) {
    if (displayInterval <= 0.0f) return measuredSeconds;
    residual_ += measuredSeconds;
    double intervals = std::round(residual_ / displayInterval);
    double tolerance = std::min(0.001, 0.2 * displayInterval);
    if (intervals >= 1.0 && std::abs(residual_ - intervals * displayInterval) < tolerance) {
      double smoothed = intervals * displayInterval;
      residual_ -= smoothed;
      return static_cast<float>(smoothed);
    }
    residual_ = 0.0;
    return measuredSeconds;
  }

 private:
  double residual_ = 0.0;
};

}  // namespace archipelago
