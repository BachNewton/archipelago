#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace archipelago::render {

struct Camera {
  glm::vec3 position{0.0f, 2.0f, 10.0f};
  glm::vec3 target{0.0f};
  glm::vec3 up{0.0f, 1.0f, 0.0f};
  float verticalFov = glm::radians(50.0f);
  float nearPlane = 0.1f;
  float farPlane = 300.0f;

  // The direction from the camera through a point of the picture, from (0, 0) at its top left to
  // (1, 1) at its bottom right, for a picture `aspect` times as wide as it is high: where the
  // mouse cursor points, for instance.
  glm::vec3 directionThrough(glm::vec2 point, float aspect) const {
    glm::vec3 forward = glm::normalize(target - position);
    glm::vec3 right = glm::normalize(glm::cross(forward, up));
    glm::vec3 above = glm::cross(right, forward);
    float halfHeight = std::tan(verticalFov * 0.5f);
    return glm::normalize(forward + right * ((point.x * 2.0f - 1.0f) * halfHeight * aspect) +
                          above * ((1.0f - point.y * 2.0f) * halfHeight));
  }
};

// Plain and checkered surfaces are lit; a glowing one shows its color as it is, unlit, like a
// flame or a laser. Rock is lit, bumpy and mottled: its texture comes from where each point is in
// the shape's own space, in meters, so it moves with the shape and carries on across a cut, as long
// as the pieces keep the space of the shape they came from.
enum class Surface : std::uint8_t { Plain, Checkered, Glowing, Rock };

// A shape made of triangles, in its own space. One Mesh is shared by everything drawn with it:
// the renderer copies it to the GPU when it's first drawn (or prepared, see IslandContext::prepare)
// and keeps the copy while the Mesh exists and is drawn, giving it up a few seconds after it was
// last drawn, so make it once, not every frame.
struct Mesh {
  struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv{0.0f};  // where on its material's pictures: (0, 0) at their top left, (1, 1) at the bottom right
  };
  // For a mesh that bends with a skeleton: up to four bones per vertex and how much each moves it,
  // the weights adding up to 255. Empty for a mesh that doesn't bend.
  struct Influence {
    glm::u16vec4 bones{0};
    glm::u8vec4 weights{0};
  };
  std::vector<Vertex> vertices;
  std::vector<Influence> influences;   // one per vertex, or none
  // Each vertex's color, times the model's and its material's, blended across each triangle: for a
  // surface that changes color across its shape, such as rock pink by the water and lichen-grey
  // above. One per vertex, or none for white; alpha is unused.
  std::vector<glm::u8vec4> colors;
  std::vector<std::uint32_t> indices;  // three per triangle, counter-clockwise seen from outside
};

// A picture wrapped onto meshes by their vertices' uv. Like a Mesh, one Texture is shared by
// everything that uses it, and the renderer keeps its copy on the GPU while it exists.
struct Texture {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> rgba;  // row by row from the top
  bool color = true;               // a picture of colors, in sRGB; false for data, such as a normal map
};

// What a surface is made of, from pictures, as physically based materials describe it (glTF's
// metallic-roughness): its color, which way it faces at each point, how rough or polished it is,
// whether it's metal, how much of the sky's light reaches into its crevices, and how high each
// point stands. Any picture left out changes nothing: without a color picture the surface is the
// model's color, without a normal map it's as smooth as its mesh, and without a surface picture
// it's `roughness` and `metalness` everywhere, fully open to the sky and flat.
struct Material {
  std::shared_ptr<const Texture> color;   // times the model's color
  std::shared_ptr<const Texture> normal;  // which way the surface faces at each point, green toward the picture's top
  // Red: occlusion, how much of the sky's light reaches each point (1 all of it); green:
  // roughness, times `roughness`; blue: metalness, times `metalness`; alpha: height, 0 the lowest
  // point and 1 the highest, `height` meters apart. Red, green and blue are glTF's
  // occlusion-roughness-metalness picture.
  std::shared_ptr<const Texture> surface;
  float roughness = 0.6f;  // 0 polished like glass, 1 matte like chalk
  float metalness = 0.0f;  // 0 stone, wood or skin; 1 bare metal
  float height = 0.0f;     // meters between the surface picture's lowest and highest points: 0 for flat
  // Where water washes over it: 0 sheds it as rock does, keeping a shining film for most of a
  // minute and darkening a little; 1 soaks it up as sand does, the film gone in a second or two and
  // the ground left much darker, for minutes.
  float soak = 0.0f;
  bool cutout = false;     // where the color picture's alpha is below a half, there's no surface
  // How far the pictures span in the mesh's uv: they repeat every this many units. A mesh with uv
  // in meters, such as ground, sets it to a picture's real width.
  float pictureSize = 1.0f;
  // A picture laid once over a region of the mesh's uv, for detail that doesn't repeat, such as the
  // cracks and patches of color on ground made in code: its color multiplies the surface's, and its
  // alpha is a height, `overlayRelief` meters from 0 to 1, whose slope tilts the surface, so a
  // groove in it catches the light. Outside the region it changes nothing.
  std::shared_ptr<const Texture> overlay;
  glm::vec2 overlayCorner{0.0f};  // the region's smallest u and v
  float overlaySize = 1.0f;       // uv units along each side
  float overlayRelief = 0.0f;
  // For large surfaces such as ground: the pictures are laid in hexagons about a picture across,
  // each shifted and turned at random, blending between them, with a slow variation in tone, so
  // one small picture repeated over a wide area shows no grid. It reads each picture three times.
  bool varied = false;
};

// A mesh placed, rotated and sized by its transform.
struct Model {
  std::shared_ptr<const Mesh> mesh;
  glm::mat4 transform{1.0f};
  glm::vec3 color{0.8f};  // linear RGB; above 1 on a glowing surface for extra brightness
  Surface surface = Surface::Plain;
  std::shared_ptr<const Material> material;  // none for a plain surface
  // For a mesh with influences: each bone's matrix from the mesh's own pose to the one it's in now,
  // in the model's space, before the transform. Models posed alike can share one.
  std::shared_ptr<const std::vector<glm::mat4>> pose;
};

// A unit cube, placed, rotated and sized by its transform.
struct Box {
  glm::mat4 transform{1.0f};
  glm::vec3 color{0.8f};  // linear RGB
  Surface surface = Surface::Plain;
};

// A light shining in every direction from a point, fading to nothing at its radius, such as an
// explosion's flash.
struct PointLight {
  glm::vec3 position{0.0f};
  glm::vec3 color{1.0f};  // linear RGB, times its brightness
  float radius = 10.0f;
};

// What's above: a plain sky, or Earth's air lit by the sun.
enum class Sky : std::uint8_t {
  // The sky is skyColor, the light on shapes is sunColor and the ambient light as set, and haze
  // fades into skyColor. Colors show as they are, 1 being the screen's full brightness.
  Plain,
  // Earth's air, lit by the sun where it is, in real units: sunColor is its light above the air, in
  // lux (about 120,000). The sky's color, the light it gives, the sun's color through the air and
  // the haze over distance all follow from it, so skyColor, the ambient light and the haze settings are left unused. The picture is
  // exposed like a camera's, adapting over a second or so as eyes do, from noon to a dark night.
  Atmosphere,
};

// The ground's height over a square, for water to know how deep it is everywhere: the depth
// colors the water, calms its waves near the shore and puts foam along the waterline. Like a Mesh,
// one HeightMap is shared by everything that uses it, and the renderer keeps its copy on the GPU
// while it exists.
struct HeightMap {
  glm::vec2 corner{0.0f};    // the square's smallest x and z
  float size = 1.0f;         // meters along each side
  std::uint32_t resolution = 1;  // points along each side, the first at the corner, the last at the far edge
  std::vector<float> heights;    // resolution × resolution, in rows along x, row by row along z
};

// A sea or lake: a level surface stretching to the horizon, its waves raised by the wind. Light
// reflects off it, more at a glancing angle; the sun glints in it; and light going in is
// absorbed and scattered by the water, so the bottom shows through shallows and fades with depth.
struct Water {
  float level = 0.0f;
  float time = 0.0f;              // seconds, which the waves move by: advance it to animate them
  glm::vec2 wind{5.0f, 0.0f};     // meters a second along x and z, the way it blows: the waves' size and heading
  // How far the wind has blown over open water to get here, in meters: the same wind raises
  // longer, higher waves across an open sea than in a sound among islands.
  float fetch = 30000.0f;
  // About how high the highest third of the waves stand, trough to crest, in meters, for this wind
  // and fetch: for keeping a camera above them.
  float waveHeight() const;
  // How much of each color the water takes out of light per meter, and how much it sends off in
  // other directions: absorbing blue and scattering more makes the murky green-brown of the Baltic.
  glm::vec3 absorption{0.45f, 0.12f, 0.3f};
  glm::vec3 scattering{0.25f, 0.3f, 0.25f};
  float crestLight = 1.0f;  // how brightly the sun shines through thin crests, with it behind them
  // Whitecaps: foam where the sea's main crests break, persisting, spreading and fading behind them.
  struct Whitecaps {
    float amount = 1.0f;  // times the share of the sea real whitecaps cover at this wind (Monahan's)
    float fade = 4.0f;    // seconds foam takes to fade to about a third
    float albedo = 0.5f;  // the share of light fresh foam sends back, as measured on real foam
    float glow = 0.08f;   // how brightly the bubbles under foam light up the water
    glm::vec3 glowColor{-1.0f};  // their color; negative for the water's own, from its absorption
    float softness = 0.0f;  // the white water's edges: 0 crisp lace, as real foam, to 1 soft patches
  } whitecaps;
  std::shared_ptr<const HeightMap> ground;  // none: deep everywhere
  // For looking at the water's parts one at a time: another way of drawing it, and switches that
  // take each part away, from its shape and from how it's shaded. The defaults draw it as it is.
  struct Debug {
    enum class View : std::uint8_t {
      Lit,     // as it is
      Clay,    // the surface's own shape: matte grey under a low light from upwind and to the side
      Height,  // colored by height against the waves' height: blue troughs to red crests
      Foam,    // how much foam, white on black
      Breaking,  // the clay, with foam faintly blue and where a main crest is breaking right now red
      Wireframe,  // the clay, with the edges of its triangles, fading far away where they crowd
    };
    View view = View::Lit;
    std::array<bool, 3> patches{true, true, true};  // the main waves, the middle ones, the small ripples
    bool finest = true;    // ripples finer still, near the camera; off, the surface is only rougher
    bool sideways = true;  // points pushed sideways toward the crests
    bool lean = true;      // the main waves leaning downwind
    bool gusts = true;
    bool steepening = true;  // main crests sharpening and leaning further as they break
    bool foam = true;        // the foam left behind
    bool whiteWater = true;  // the white water on crests breaking right now
    bool body = true;        // the lumpy heap it stands up in
    bool clumps = true;      // its clumps, standing on the water near the camera
    bool shore = true;       // the water of the last stretch before land, flowing over the ground
    // For working on one whitecap: in place of the main waves, a single wave as long as they are, whose
    // crest grows, breaks at the same spot and dies away, over and over.
    bool oneWave = false;
    glm::vec2 oneWaveAt{0.0f};  // the spot, in x and z
    // How white water is made, while its look is being chosen.
    enum class Whitecap : std::uint8_t {
      Pattern,    // a bubble pattern on the surface
      Painted,    // solid white on the crest's front, thin veins of foam behind it, all on the surface
      Thick,      // a layer of foam standing on the water, looked into along each line of sight
      Spray,      // thick, with fine spray flung off the crest
      Spilling,   // white water of its own on the crests that spill, the foam it leaves, and spray the wind takes
    };
    Whitecap whitecap = Whitecap::Pattern;
    // With spilling white water, how hard crests spill, times: how high the white water stands and how
    // much spray comes off it; below 1, how white a spilling crest turns as well.
    float spilling = 1.0f;
  } debug;
};

// Clouds, with an atmosphere: a layer of cumulus, each flat underneath and heaped up above, drawn
// as a volume, so they're looked up at from the ground, down on from above, and flown through. The
// sun lights them through the air, so they redden with it at dusk, and whatever the scene draws
// stands in front of the cloud behind it. The layer follows the Earth's curve, as the sky does.
struct Clouds {
  float coverage = 0.45f;     // how much of the sky they fill: 0 clear, 1 overcast
  float base = 1200.0f;       // meters up, where their flat undersides are
  float thickness = 2200.0f;  // meters from there to the highest tops
  float density = 1.0f;       // times a fair-weather cumulus's
  glm::vec2 drift{0.0f};      // meters along x and z the wind has carried them: add to it to move them
  // How much of their light the automatic exposure counts. It shows the scene's bright part as
  // middle grey, which would turn sunlit cloud grey and the sky behind it dark; counted at about a
  // quarter, what grey rock in the same light would send back, cloud shows as the white it is. 1
  // counts it like anything else.
  float metered = 0.25f;
  // Sunbeams: the air under the clouds left dark where they shade it, so the lit air between
  // shadows stands out.
  bool sunbeams = false;
  // Their shadows on everything the sun lights: shapes, and water where it reads the sun's shadow.
  bool shadows = false;
  // Damp air under the clouds: this many times the air's own haze, added from the ground to their
  // bases, which shows sunbeams from the side as well as toward the sun, and pales what's seen
  // through it. 0 for none.
  float haze = 0.0f;
  // The noise their lumps are made from, while the owner chooses one.
  enum class Noise : std::uint8_t {
    Cellular,  // round billows, each its own size, moving a cloud's surface in and out
    Smooth,    // smooth noise in their place
    Blended,   // smooth noise swollen by billows: the blend the usual recipe (Guerrilla's, for Horizon Zero Dawn) builds clouds from
  };
  Noise noise = Noise::Cellular;
  // How finely they're worked out, which is what they cost.
  struct Quality {
    float scale = 0.5f;  // their picture's width and height against the scene's
    int steps = 128;     // the most steps along one sight line
    int sunSteps = 6;    // steps from each of those toward the sun, for the cloud's own shadow
  } quality;
};

// Everything to draw in one frame.
struct Scene {
  static constexpr std::size_t kMaxLights = 8;

  Camera camera;
  Sky sky = Sky::Plain;
  glm::vec3 sunDirection = glm::normalize(glm::vec3(0.4f, 1.0f, 0.3f));  // pointing toward the sun
  glm::vec3 sunColor = glm::vec3(1.0f, 0.92f, 0.8f) * 1.6f;              // linear RGB, times its brightness
  // With an atmosphere: the stars turning overhead.
  glm::mat3 starRotation{1.0f};  // from directions in the world to the stars' own
  // With an atmosphere: how many stops brighter than the automatic exposure the picture is shown.
  float exposureCompensation = 0.0f;
  glm::vec3 skyColor{0.42f, 0.55f, 0.75f};                                // linear RGB
  // The soft light on what the sun doesn't reach: from above (the sky) on surfaces facing up,
  // from below (the ground) on those facing down, and a blend between.
  glm::vec3 ambientAbove{0.19f, 0.25f, 0.34f};
  glm::vec3 ambientBelow{0.081f, 0.068f, 0.054f};
  // Distant things fade into the sky color, from hazeStart over hazeRange meters; a range of 0
  // means no haze, as in space.
  float hazeStart = 40.0f;
  float hazeRange = 120.0f;
  // A field of stars behind everything, with a plain sky; an atmosphere always has them, showing
  // when it's dark enough.
  bool stars = false;
  // The sun's disc in the sky, this many radians across from its middle to its edge; 0 for none.
  float sunSize = 0.0f;
  // Whether shapes cast shadows from the sun on each other, within shadowDistance meters of the
  // camera. Glowing surfaces never do.
  bool shadows = false;
  float shadowDistance = 80.0f;
  std::vector<Box> boxes;
  std::vector<Model> models;
  std::vector<PointLight> lights;  // the first kMaxLights shine
  std::optional<Water> water;
  std::optional<Clouds> clouds;
};

}  // namespace archipelago::render
