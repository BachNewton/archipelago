#pragma once

#include <archipelago/render/scene.hpp>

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
};

Markers makeMarkers();

}  // namespace archipelago::waterlab
