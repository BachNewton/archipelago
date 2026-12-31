// Checks that motion on screen is even when the simulation's step rate and the display's
// refresh rate differ. A box glides at a steady speed; for every displayed frame the test
// records how far it moved since the previous frame. Even motion means those distances barely
// change from frame to frame.

#include <archipelago/physics/world.hpp>

#include "runtime/fixed_step.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace {

using namespace archipelago;

struct Result {
  float unevenness;  // the largest frame-to-frame change in distance moved, relative to the average distance
};

// Simulates `seconds` of display at `refreshHz`, with the frame clock wobbling by up to
// `wobbleMs`, drawing either the blended pose or the latest step's pose.
Result run(float stepHz, float refreshHz, float wobbleMs, bool blend, bool smooth) {
  physics::World world(physics::World::Threads::Caller);
  world.setGravity(glm::vec3(0.0f));
  physics::Body box = world.addBox({.linearVelocity = {10.0f, 0.0f, 0.0f}});

  FixedStepClock clock(1.0f / stepHz);
  FrameTimeSmoother smoother;
  float interval = 1.0f / refreshHz;
  std::mt19937 random(1234);
  std::uniform_real_distribution<float> wobble(-wobbleMs / 1000.0f, wobbleMs / 1000.0f);

  // The display shows frames at exact intervals; the measured frame time wobbles around them,
  // and the wobble of one frame is made up in the next, as it is for a real vsynced display.
  std::vector<float> positions;
  float previousError = 0.0f;
  for (int frame = 0; frame < static_cast<int>(refreshHz * 3.0f); ++frame) {
    float error = wobble(random);
    float measured = interval + error - previousError;
    previousError = error;
    float seconds = smooth ? smoother.next(measured, interval) : measured;
    for (int steps = clock.advance(seconds); steps > 0; --steps) world.step(clock.stepSeconds());
    world.setBlend(blend ? clock.blend() : 1.0f);
    positions.push_back(world.pose(box).position.x);
  }

  // The first frames are skipped: before the second step there is nothing to blend from.
  constexpr std::size_t kWarmUpFrames = 10;
  std::vector<float> moved;
  for (std::size_t i = kWarmUpFrames + 1; i < positions.size(); ++i) moved.push_back(positions[i] - positions[i - 1]);
  float average = (positions.back() - positions[kWarmUpFrames]) / static_cast<float>(moved.size());
  float worst = 0.0f;
  for (std::size_t i = 1; i < moved.size(); ++i) worst = std::max(worst, std::abs(moved[i] - moved[i - 1]));
  return {worst / average};
}

}  // namespace

int main() {
  constexpr float kAllowed = 0.02f;  // 2% of a frame's movement
  struct Case {
    float stepHz, refreshHz, wobbleMs;
  };
  const Case cases[] = {{60, 100, 0},    {60, 100, 0.3f}, {60, 100, 0.8f},  {60, 144, 0.3f},
                        {60, 60, 0.3f}, {30, 100, 0.3f}, {120, 100, 0.3f}};

  bool passed = true;
  std::printf("%-26s %12s %12s %12s\n", "steps/s, refresh, wobble", "unblended", "blended", "+ smoothed");
  for (const Case& c : cases) {
    float unblended = run(c.stepHz, c.refreshHz, c.wobbleMs, false, false).unevenness;
    float blended = run(c.stepHz, c.refreshHz, c.wobbleMs, true, false).unevenness;
    float smoothed = run(c.stepHz, c.refreshHz, c.wobbleMs, true, true).unevenness;
    bool ok = smoothed <= kAllowed;
    passed = passed && ok;
    std::printf("%4.0f, %4.0f Hz, %.1f ms      %11.1f%% %11.1f%% %11.1f%%  %s\n", c.stepHz, c.refreshHz, c.wobbleMs,
                unblended * 100.0f, blended * 100.0f, smoothed * 100.0f, ok ? "ok" : "UNEVEN");
  }
  std::printf("%s\n", passed ? "Motion is even." : "Motion is uneven.");
  return passed ? 0 : 1;
}
