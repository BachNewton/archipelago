#include "render/glare.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <random>

namespace archipelago::render {
namespace {

using Complex = std::complex<float>;

// Fourier transform of one row or column in place, `size` a power of two.
void transform(Complex* values, int size, int stride) {
  for (int i = 1, j = 0; i < size; ++i) {
    int bit = size >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(values[i * stride], values[j * stride]);
  }
  for (int length = 2; length <= size; length <<= 1) {
    float angle = -2.0f * std::numbers::pi_v<float> / static_cast<float>(length);
    Complex step(std::cos(angle), std::sin(angle));
    for (int start = 0; start < size; start += length) {
      Complex turn(1.0f, 0.0f);
      for (int k = 0; k < length / 2; ++k) {
        Complex& a = values[(start + k) * stride];
        Complex& b = values[(start + k + length / 2) * stride];
        Complex t = b * turn;
        b = a - t;
        a += t;
        turn *= step;
      }
    }
  }
}

// Wyman, Sloan and Shirley's fit to the eye's color sensitivities (CIE 1931), by wavelength in
// nanometers, turned into linear sRGB.
glm::vec3 spectralColor(float nanometers) {
  auto lobe = [nanometers](float middle, float below, float above) {
    float t = (nanometers - middle) / (nanometers < middle ? below : above);
    return std::exp(-0.5f * t * t);
  };
  float x = 1.056f * lobe(599.8f, 37.9f, 31.0f) + 0.362f * lobe(442.0f, 16.0f, 26.7f) - 0.065f * lobe(501.1f, 20.4f, 26.2f);
  float y = 0.821f * lobe(568.8f, 46.9f, 40.5f) + 0.286f * lobe(530.9f, 16.3f, 31.1f);
  float z = 1.217f * lobe(437.0f, 11.8f, 36.0f) + 0.681f * lobe(459.0f, 26.0f, 13.8f);
  return {3.2406f * x - 1.5372f * y - 0.4986f * z, -0.9689f * x + 1.8758f * y + 0.0415f * z,
          0.0557f * x - 0.2040f * y + 1.0570f * z};
}

}  // namespace

std::vector<glm::vec4> makeGlarePattern(int size, std::uint32_t seed) {
  const int n = 512;  // the eye's opening, sampled
  std::mt19937 random(seed);
  std::uniform_real_distribution<float> unit(0.0f, 1.0f);

  // The opening of a relaxed eye: the pupil, its edge a little uneven and its size a little
  // different each time, and tiny particles in the lens, each blocking the light. (Squinting
  // would add eyelashes across it, which streak the glare.)
  std::vector<Complex> opening(static_cast<std::size_t>(n) * n);
  const float middle = n * 0.5f;
  const float pupil = 110.0f * (0.97f + 0.06f * unit(random));
  float wobble[8];
  for (float& w : wobble) w = (unit(random) - 0.5f) * 0.04f;
  struct Speck {
    glm::vec2 at;
    float radius;
  };
  std::vector<Speck> specks(4000);
  for (Speck& speck : specks) {
    float r = pupil * std::sqrt(unit(random)), a = unit(random) * 2.0f * std::numbers::pi_v<float>;
    speck = {glm::vec2(middle) + r * glm::vec2(std::cos(a), std::sin(a)), 0.4f + 1.1f * unit(random) * unit(random)};
  }
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      glm::vec2 p(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
      glm::vec2 from = p - glm::vec2(middle);
      float angle = std::atan2(from.y, from.x);
      float edge = pupil * (1.0f + wobble[0] * std::cos(angle) + wobble[1] * std::sin(2.0f * angle) +
                            wobble[2] * std::cos(3.0f * angle + 1.0f) + wobble[3] * std::sin(5.0f * angle));
      float open = std::clamp(edge - glm::length(from) + 0.5f, 0.0f, 1.0f);
      opening[static_cast<std::size_t>(y) * n + x] = open;
    }
  }
  for (const Speck& speck : specks) {
    int x0 = std::max(0, static_cast<int>(speck.at.x - 4.0f)), x1 = std::min(n - 1, static_cast<int>(speck.at.x + 4.0f));
    int y0 = std::max(0, static_cast<int>(speck.at.y - 4.0f)), y1 = std::min(n - 1, static_cast<int>(speck.at.y + 4.0f));
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        float d = glm::length(glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - speck.at);
        opening[static_cast<std::size_t>(y) * n + x] *= std::clamp(d - speck.radius + 0.5f, 0.0f, 1.0f);
      }
    }
  }
  // How the light spreads from the opening (Fraunhofer diffraction): the strength of its
  // Fourier transform, with the light's middle moved to the picture's.
  for (int y = 0; y < n; ++y) transform(&opening[static_cast<std::size_t>(y) * n], n, 1);
  for (int x = 0; x < n; ++x) transform(&opening[static_cast<std::size_t>(x)], n, n);
  std::vector<float> spread(static_cast<std::size_t>(n) * n);
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      Complex value = opening[static_cast<std::size_t>((y + n / 2) % n) * n + (x + n / 2) % n];
      spread[static_cast<std::size_t>(y) * n + x] = std::norm(value);
    }
  }
  auto spreadAt = [&](glm::vec2 p) {
    p += glm::vec2(middle);
    int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
    if (x < 0 || y < 0 || x >= n - 1 || y >= n - 1) return 0.0f;
    float fx = p.x - static_cast<float>(x), fy = p.y - static_cast<float>(y);
    auto at = [&](int i, int j) { return spread[static_cast<std::size_t>(j) * n + i]; };
    return (at(x, y) * (1.0f - fx) + at(x + 1, y) * fx) * (1.0f - fy) + (at(x, y + 1) * (1.0f - fx) + at(x + 1, y + 1) * fx) * fy;
  };

  // Over sunlight's colors: each wavelength spreads the light in proportion to it.
  std::vector<glm::vec3> colors(static_cast<std::size_t>(size) * size, glm::vec3(0.0f));
  glm::vec3 white(0.0f);
  const float reach = middle * 0.95f;  // the spread's own texels the picture reaches, for green light
  for (float nanometers = 400.0f; nanometers <= 700.0f; nanometers += 6.0f) {
    glm::vec3 color = spectralColor(nanometers);
    white += color;
    float scale = 550.0f / nanometers;
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        glm::vec2 p = (glm::vec2(static_cast<float>(x), static_cast<float>(y)) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
        colors[static_cast<std::size_t>(y) * size + x] += color * spreadAt(p * reach * scale) * scale * scale;
      }
    }
  }
  for (glm::vec3& c : colors) c = glm::max(c / white, glm::vec3(0.0f));

  // Each ring's average brightness, to divide by, so the picture holds only the pattern.
  std::vector<double> ringSum(static_cast<std::size_t>(size), 0.0);
  std::vector<int> ringCount(static_cast<std::size_t>(size), 0);
  auto ringOf = [size](int x, int y) {
    glm::vec2 p = glm::vec2(static_cast<float>(x), static_cast<float>(y)) + 0.5f - glm::vec2(static_cast<float>(size) * 0.5f);
    return static_cast<int>(glm::length(p));
  };
  const glm::vec3 luminance(0.2126f, 0.7152f, 0.0722f);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      int ring = ringOf(x, y);
      ringSum[static_cast<std::size_t>(ring)] += glm::dot(colors[static_cast<std::size_t>(y) * size + x], luminance);
      ringCount[static_cast<std::size_t>(ring)] += 1;
    }
  }
  std::vector<glm::vec4> pattern(static_cast<std::size_t>(size) * size);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      int ring = ringOf(x, y);
      double average = ringSum[static_cast<std::size_t>(ring)] / std::max(ringCount[static_cast<std::size_t>(ring)], 1);
      glm::vec3 c = ring < 2 || average <= 0.0 ? glm::vec3(1.0f)
                                                : colors[static_cast<std::size_t>(y) * size + x] / static_cast<float>(average);
      pattern[static_cast<std::size_t>(y) * size + x] = glm::vec4(glm::min(c, glm::vec3(12.0f)), 1.0f);
    }
  }
  return pattern;
}

}  // namespace archipelago::render
