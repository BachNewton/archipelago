#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace archipelago::render {

struct Camera {
  glm::vec3 position{0.0f, 2.0f, 10.0f};
  glm::vec3 target{0.0f};
  float verticalFov = glm::radians(50.0f);
  float nearPlane = 0.1f;
  float farPlane = 300.0f;
};

enum class Surface : std::uint8_t { Plain, Checkered };

// A unit cube, placed, rotated and sized by its transform.
struct Box {
  glm::mat4 transform{1.0f};
  glm::vec3 color{0.8f};  // linear RGB
  Surface surface = Surface::Plain;
};

// Everything to draw in one frame.
struct Scene {
  Camera camera;
  glm::vec3 sunDirection = glm::normalize(glm::vec3(0.4f, 1.0f, 0.3f));  // pointing toward the sun
  glm::vec3 skyColor{0.42f, 0.55f, 0.75f};                                // linear RGB
  std::vector<Box> boxes;
};

}  // namespace archipelago::render
