#include "CylinderPenetrationFixtures.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <random>
#include <span>

namespace {
  using namespace cylinderPenetrationFixtures;
}

// Close to its axis, what is left of a direction once the axial part is taken away is mostly rounding.
TEST(CylinderPenetrationTest, TheSupportPointIsFurthestForDirectionsCloseToTheAxis)
{
  Draw draw{ std::mt19937(4u) };
  int fallingShort = 0;
  int outside = 0;
  for (int round = 0; round < 20000; ++round)
  {
    const glm::vec3 towards = draw.vector(-1, 1);
    const CylinderSupport cylinder{ glm::vec3(0), glm::normalize(towards), 0.05f, 1.0f };
    const float exponent = draw.between(-7.0f, -1.0f);
    const glm::vec3 tilt = draw.vector(-1, 1) * std::pow(10.0f, exponent);
    const glm::vec3 direction = glm::normalize(cylinder.axis * (round % 2 == 0 ? 1.0f : -1.0f) + tilt);

    const glm::dvec3 axis = glm::normalize(glm::dvec3(cylinder.axis));
    const glm::dvec3 wide(direction);
    const double along = glm::dot(wide, axis);
    const double reach = std::abs(along) * 0.05 + glm::length(wide - along * axis) * 1.0;

    const glm::dvec3 point(cylinder.furthestPoint(direction));
    const double height = glm::dot(point, axis);
    fallingShort += glm::dot(wide, point) < reach - 1e-4 ? 1 : 0;
    outside += std::abs(height) > 0.05 + 1e-4 || glm::length(point - height * axis) > 1.0 + 1e-4 ? 1 : 0;
  }

  EXPECT_EQ(fallingShort, 0);
  EXPECT_EQ(outside, 0);
}

// A guard: these pairs were right before cylinders' near-axial points were.
TEST(CylinderPenetrationTest, OtherShapesAreAsDeepInCylindersAsASearchSays)
{
  const Kind others[] = { flats[0], flats[2], flats[3], rounds[0], rounds[1] };
  expectAccurate(others, std::span(cylinders).subspan(0, 1));
  expectAccurate(others, std::span(cylinders).subspan(3, 1));
}
