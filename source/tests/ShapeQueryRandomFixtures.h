#ifndef SHAPEQUERYRANDOMFIXTURES_H
#define SHAPEQUERYRANDOMFIXTURES_H

#include <glm/vec3.hpp>
#include <cstdint>
#include <random>

namespace shapeQueryRandomFixtures {
  // Draws are spelled out rather than taken from std distributions, so a seed means the same scene everywhere.
  struct Random {
    std::mt19937 engine;

    uint32_t below(const uint32_t bound)
    {
      return engine() % bound;
    }

    float between(const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }

    glm::vec3 vector(const float low, const float high)
    {
      const float x = between(low, high);
      const float y = between(low, high);

      return { x, y, between(low, high) };
    }
  };
}

#endif //SHAPEQUERYRANDOMFIXTURES_H
