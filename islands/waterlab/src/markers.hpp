#pragma once

#include <archipelago/render/scene.hpp>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <memory>
#include <vector>

namespace archipelago::waterlab {

// Nautical markers standing in the water, as on the Gulf of Finland (IALA region A): spar buoys
// for the channel's sides (red, port, with a can on top; green, starboard, with a cone), the four
// cardinal marks in their black and yellow with their double cones, and a round yellow buoy with
// an X on its mast. Taut lines hold them still and there's no swell, so they never bob. They
// test reflection, the bend of a post seen through the water, and water meeting an object. In
// front of each shore's view stands a tide gauge, marked every 10 cm, for judging the waves'
// height.
struct Markers {
  std::shared_ptr<const render::Mesh> mesh;  // all of them, colored per vertex, in the world's space
  std::vector<render::Box> boxes;            // the buoy's X
  // For scale out at sea: poles 10 m apart, banded by the meter, and a person 1.8 m tall.
  std::shared_ptr<const render::Mesh> scale;
};

Markers makeMarkers();

// The side of a small boat to stand at and look out from: a deck with a painted steel rail along
// both sides. In the boat's own space: the calm water's level at y 0, along the boat x, and out over
// the rail -z.
struct Boat {
  static constexpr float kDeck = 2.3f;                 // the deck's height over the calm water
  static constexpr glm::vec3 kEye{0.0f, kDeck + 1.65f, -0.45f};  // a person's, standing a step back from the rail
  std::shared_ptr<const render::Mesh> tube;            // a white tube a meter long and across, standing on y 0
  std::vector<glm::mat4> tubes;                        // where the rail's tubes go
  std::vector<render::Box> boxes;                      // the deck and its edges
};

Boat makeBoat();

}  // namespace archipelago::waterlab
