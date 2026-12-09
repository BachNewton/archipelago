#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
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
// the renderer keeps its copy on the GPU for as long as the Mesh exists, so make it once, not
// every frame.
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

// What a surface is made of, from pictures. Any picture left out changes nothing: without a color
// picture the surface is the model's color, without a normal map it's as smooth as its mesh, and
// without a shine picture its highlight is shineColor everywhere.
struct Material {
  std::shared_ptr<const Texture> color;   // times the model's color
  std::shared_ptr<const Texture> normal;  // which way the surface faces at each point, green toward the picture's top
  std::shared_ptr<const Texture> shine;   // times shineColor: how brightly each point reflects the sun
  glm::vec3 shineColor{0.0f};             // linear RGB; black for no highlight
  float shininess = 20.0f;                // how tight the highlight is: 2 is a broad sheen, 100 a pinpoint
  bool cutout = false;                    // where the color picture's alpha is below a half, there's no surface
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

// What's above: a plain sky, or Earth's air lit by the sun and moon.
enum class Sky : std::uint8_t {
  // The sky is skyColor, the light on shapes is sunColor and the ambient light as set, and haze
  // fades into skyColor. Colors show as they are, 1 being the screen's full brightness.
  Plain,
  // Earth's air, lit by the sun and the moon where they are, in real units: sunColor and moonColor
  // are their light above the air, in lux (the sun's about 120,000). The sky's color, the light it
  // gives, the sun's and moon's color through the air and the haze over distance all follow from
  // them, so skyColor, the ambient light and the haze settings are left unused. The picture is
  // exposed like a camera's, adapting over a second or so as eyes do, from noon to a dark night.
  Atmosphere,
};

// Everything to draw in one frame.
struct Scene {
  static constexpr std::size_t kMaxLights = 8;

  Camera camera;
  Sky sky = Sky::Plain;
  glm::vec3 sunDirection = glm::normalize(glm::vec3(0.4f, 1.0f, 0.3f));  // pointing toward the sun
  glm::vec3 sunColor = glm::vec3(1.0f, 0.92f, 0.8f) * 1.6f;              // linear RGB, times its brightness
  // With an atmosphere: the moon, and the stars turning overhead. The moon's light changes with its
  // phase, about 0.3 lux when full; its disc is the sun's size, lit from the sun's side.
  glm::vec3 moonDirection{0.0f, -1.0f, 0.0f};
  glm::vec3 moonColor{0.0f};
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
  // With an atmosphere, the moon's too.
  float sunSize = 0.0f;
  // Whether shapes cast shadows from the sun on each other, within shadowDistance meters of the
  // camera; with an atmosphere, from the moon while the sun is down. Glowing surfaces never do.
  bool shadows = false;
  float shadowDistance = 80.0f;
  std::vector<Box> boxes;
  std::vector<Model> models;
  std::vector<PointLight> lights;  // the first kMaxLights shine
};

}  // namespace archipelago::render
