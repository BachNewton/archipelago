#include <archipelago/kits/sky_clock.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace archipelago::kits {
namespace {

constexpr double kDegrees = std::numbers::pi / 180.0;
// The sun's light above the air, in lux: very slightly warm white.
const glm::vec3 kSunlight = glm::vec3(1.0f, 0.97f, 0.93f) * 120000.0f;
// The full moon's light above the air, in lux.
constexpr double kFullMoonLux = 0.27;

// Days from the start of 2000 (noon, Universal Time), the reference astronomers count from.
double daysSince2000(int year, int month, int day, double universalHours) {
  // The Julian day number, by the Gregorian calendar.
  int a = (14 - month) / 12;
  int y = year + 4800 - a;
  int m = month + 12 * a - 3;
  long julianDay = day + (153 * m + 2) / 5 + 365L * y + y / 4 - y / 100 + y / 400 - 32045;
  return static_cast<double>(julianDay) - 2451545.0 + (universalHours - 12.0) / 24.0;
}

// A direction among the stars, by right ascension and declination (radians), as seen from the
// place at a sidereal time: east, north and up.
glm::dvec3 localDirection(double rightAscension, double declination, double siderealTime, double latitude) {
  double hourAngle = siderealTime - rightAscension;
  double east = -std::cos(declination) * std::sin(hourAngle);
  double north = std::cos(latitude) * std::sin(declination) - std::sin(latitude) * std::cos(declination) * std::cos(hourAngle);
  double up = std::sin(latitude) * std::sin(declination) + std::cos(latitude) * std::cos(declination) * std::cos(hourAngle);
  return {east, north, up};
}

// Ecliptic longitude and latitude (radians) to right ascension and declination.
void toEquatorial(double longitude, double latitude, double obliquity, double& rightAscension, double& declination) {
  rightAscension = std::atan2(std::sin(longitude) * std::cos(obliquity) - std::tan(latitude) * std::sin(obliquity), std::cos(longitude));
  declination = std::asin(std::sin(latitude) * std::cos(obliquity) + std::cos(latitude) * std::sin(obliquity) * std::sin(longitude));
}

}  // namespace

void SkyClock::start(IslandContext& context, Place place) {
  place_ = place;
  place_.north = glm::normalize(glm::vec3(place.north.x, 0.0f, place.north.z));
  Tuning& tuning = context.tuning();
  tuning.bind("clock.year", year_);
  tuning.bind("clock.month", month_);
  tuning.bind("clock.day", day_);
  tuning.bind("clock.start_hour", hour_);
  tuning.bind("clock.day_minutes", dayMinutes_);
  DebugOptions& debug = context.debug();
  debug.section("Sky");
  debug.slider("Time of day", hour_, 0.0f, 24.0f, 0.25f);
  debug.slider("Day length (minutes)", dayMinutes_, 1.0f, 60.0f, 1.0f);
  debug.toggle("Clock running", running_);
}

void SkyClock::update(float seconds) {
  if (!running_ || dayMinutes_ <= 0.0f) return;
  scrub(seconds * 24.0f / (dayMinutes_ * 60.0f));
}

void SkyClock::scrub(float hours) {
  hour_ = std::fmod(hour_ + hours, 24.0f);
  if (hour_ < 0.0f) hour_ += 24.0f;
}

void SkyClock::light(render::Scene& scene) const {
  double d = daysSince2000(static_cast<int>(year_), static_cast<int>(month_), static_cast<int>(day_), hour_ - place_.utcOffset);
  double latitude = place_.latitude * kDegrees;
  double obliquity = (23.439 - 0.00000036 * d) * kDegrees;
  // Sidereal time: how far the Earth has turned against the stars, at the place's longitude.
  double sidereal = std::fmod(280.46061837 + 360.98564736629 * d + place_.longitude, 360.0) * kDegrees;

  // The sun: its mean path, corrected for the orbit's eccentricity.
  double sunAnomaly = (357.529 + 0.98560028 * d) * kDegrees;
  double sunMean = (280.459 + 0.98564736 * d) * kDegrees;
  double sunLongitude = sunMean + (1.915 * std::sin(sunAnomaly) + 0.020 * std::sin(2.0 * sunAnomaly)) * kDegrees;
  double sunAscension, sunDeclination;
  toEquatorial(sunLongitude, 0.0, obliquity, sunAscension, sunDeclination);

  // The moon: its mean path and its largest disturbances.
  double moonMean = (218.316 + 13.176396 * d) * kDegrees;
  double moonAnomaly = (134.963 + 13.064993 * d) * kDegrees;
  double moonNode = (93.272 + 13.229350 * d) * kDegrees;
  double elongation = (297.850 + 12.190749 * d) * kDegrees;
  double moonLongitude = moonMean + (6.289 * std::sin(moonAnomaly) + 1.274 * std::sin(2.0 * elongation - moonAnomaly) +
                                     0.658 * std::sin(2.0 * elongation) + 0.214 * std::sin(2.0 * moonAnomaly) -
                                     0.186 * std::sin(sunAnomaly) - 0.114 * std::sin(2.0 * moonNode)) * kDegrees;
  double moonLatitude = (5.128 * std::sin(moonNode) + 0.281 * std::sin(moonAnomaly + moonNode) +
                         0.278 * std::sin(moonAnomaly - moonNode)) * kDegrees;
  double moonAscension, moonDeclination;
  toEquatorial(moonLongitude, moonLatitude, obliquity, moonAscension, moonDeclination);

  glm::vec3 up(0.0f, 1.0f, 0.0f);
  glm::vec3 east = glm::cross(place_.north, up);
  auto toWorld = [&](glm::dvec3 local) {
    return glm::normalize(east * static_cast<float>(local.x) + place_.north * static_cast<float>(local.y) + up * static_cast<float>(local.z));
  };
  glm::vec3 toSun = toWorld(localDirection(sunAscension, sunDeclination, sidereal, latitude));
  glm::vec3 toMoon = toWorld(localDirection(moonAscension, moonDeclination, sidereal, latitude));

  // The moon's light falls faster than its lit share as it wanes from full: its rough surface
  // shadows itself when lit from the side.
  double phaseAngle = std::acos(std::clamp(-static_cast<double>(glm::dot(toSun, toMoon)), -1.0, 1.0)) / kDegrees;
  double moonLux = kFullMoonLux * std::pow(10.0, -0.4 * (0.026 * phaseAngle + 4e-9 * std::pow(phaseAngle, 4.0)));

  scene.sky = render::Sky::Atmosphere;
  scene.sunDirection = toSun;
  scene.sunColor = kSunlight;
  scene.moonDirection = toMoon;
  scene.moonColor = glm::vec3(static_cast<float>(moonLux));
  scene.sunSize = 0.00465f;

  // The stars: from the world, to east, north and up; to the sky turning about the pole, its x
  // toward the meridian on the equator; then turned by the sidereal time, to the stars' own.
  auto rows = [](glm::vec3 a, glm::vec3 b, glm::vec3 c) { return glm::transpose(glm::mat3(a, b, c)); };
  float s = static_cast<float>(std::sin(latitude)), c = static_cast<float>(std::cos(latitude));
  glm::mat3 local = rows(east, place_.north, up);
  glm::mat3 turning = rows({0.0f, -s, c}, {1.0f, 0.0f, 0.0f}, {0.0f, c, s});
  float sc = static_cast<float>(std::cos(sidereal)), ss = static_cast<float>(std::sin(sidereal));
  glm::mat3 time = rows({sc, -ss, 0.0f}, {ss, sc, 0.0f}, {0.0f, 0.0f, 1.0f});
  scene.starRotation = time * turning * local;
}

}  // namespace archipelago::kits
