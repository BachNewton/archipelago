#pragma once

#include <archipelago/engine/island.hpp>
#include <archipelago/render/scene.hpp>

#include <glm/glm.hpp>

namespace archipelago::kits {

// The sun and the stars as they are from a place on Earth at a moment, with a clock that runs, for a
// scene with an atmosphere. Accurate to about a degree, which is plenty to see by: the sun follows
// its true path for the date and place, and the stars turn about the pole.
//
// Its tuning values, under [clock] in the island's tuning.toml, set the date and how the clock
// runs:
//
//   year = 2026
//   month = 8
//   day = 25
//   start_hour = 19.0     # local time when the island opens
//   day_minutes = 20.0    # real minutes a whole day takes
//
// The debug menu gets the time of day, the day's length and whether the clock runs.
class SkyClock {
 public:
  struct Place {
    float latitude = 60.15f;   // degrees north
    float longitude = 24.95f;  // degrees east
    float utcOffset = 3.0f;    // hours ahead of UTC, in local clock time
    // Which way north is in the world: across the ground, at right angles to up.
    glm::vec3 north{0.0f, 0.0f, -1.0f};
  };

  // Declares its tuning values and debug options; call from the island's start().
  void start(IslandContext& context, Place place);
  // Moves the clock on; call from the island's update().
  void update(float seconds);
  // Puts the sun and stars into the scene, with an atmosphere.
  void light(render::Scene& scene) const;

  // Moves the clock on (or back, for a negative number) by this many hours, running or not.
  void scrub(float hours);
  // Sets the time of day, in local hours.
  void setHour(float hour);

  float hour() const { return hour_; }  // local time, 0 to 24
  bool running() const { return running_; }
  void setRunning(bool running) { running_ = running; }
  float dayMinutes() const { return dayMinutes_; }  // real minutes a whole day takes
  const Place& place() const { return place_; }
  // The date, as the tuning values set it.
  int year() const { return static_cast<int>(year_); }
  int month() const { return static_cast<int>(month_); }  // 1 for January
  int day() const { return static_cast<int>(day_); }

 private:
  Place place_;
  float year_ = 2026.0f, month_ = 8.0f, day_ = 25.0f;
  float hour_ = 19.0f;
  float dayMinutes_ = 20.0f;
  bool running_ = true;
};

}  // namespace archipelago::kits
