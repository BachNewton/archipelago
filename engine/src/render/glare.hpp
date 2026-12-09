#pragma once

#include <glm/vec4.hpp>

#include <cstdint>
#include <vector>

namespace archipelago::render {

// The pattern glare makes around a bright light, after Ritschel and others' "Temporal Glare"
// (2009): light through a relaxed eye's pupil, past small particles in its lens, spreads by
// diffraction into a fine speckle; each wavelength spreads it to its own
// size, so over all of sunlight's colors the speckle smears outward into fine needles with
// colored tips, the ciliary corona.
//
// The picture is `size` by `size`, the light at its middle, reaching kGlarePatternDegrees out to
// each edge. Each texel holds how much brighter than average for its distance from the middle
// the glare is there, by color: 1 on average around every ring, so the pattern shapes the glare
// and the glare's measured strength (see finish.slang) sets how bright it is.
inline constexpr float kGlarePatternDegrees = 12.0f;
// Each seed is the eye a moment apart: the pupil a little wider or narrower, the particles moved.
std::vector<glm::vec4> makeGlarePattern(int size, std::uint32_t seed);

}  // namespace archipelago::render
