#ifndef LIGHTPLACEMENT_H
#define LIGHTPLACEMENT_H

#include <objects/components/FiniteCheck.h>
#include <objects/components/LightRenderer.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

// The renderer throws for a zero or non-finite light direction. A zero (or near-zero) one, and a non-finite
// one, give the fallback. The length is taken in double, since a huge finite float vector overflows it.
[[nodiscard]] inline glm::vec3 guardDirection(const glm::vec3& direction, const glm::vec3& fallback)
{
  const glm::dvec3 wide(direction);
  const double length = glm::length(wide);

  if (!finiteCheck::isFinite(direction) || length < 1e-6)
  {
    return fallback;
  }

  return glm::vec3(wide / length);
}

// Finite local transforms can still multiply to a non-finite world position through the parents, which the
// renderer throws for. A directional light has no position, so it lights from anywhere.
[[nodiscard]] inline bool canPlaceLight(const LightType type, const glm::vec3& position)
{
  return type == LightType::directional || finiteCheck::isFinite(position);
}

#endif //LIGHTPLACEMENT_H
