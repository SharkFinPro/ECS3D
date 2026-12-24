#include <gtest/gtest.h>

#include "LightPlacement.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <limits>

namespace {
  using fixtures::transformOf;

  constexpr float huge = std::numeric_limits<float>::max();
  const glm::vec3 fallback(0.0f, -1.0f, 0.0f);

  void expectDirection(const glm::vec3& direction, const glm::vec3& expected)
  {
    fixtures::expectNear(guardDirection(direction, fallback), expected, 1e-5f);
  }
}

TEST(LightPlacement, AnOrdinaryDirectionIsNormalized)
{
  expectDirection(glm::vec3(3, 0, 4), glm::vec3(0.6f, 0.0f, 0.8f));
}

TEST(LightPlacement, AZeroOrNearZeroDirectionGivesTheFallback)
{
  expectDirection(glm::vec3(0), fallback);
  expectDirection(glm::vec3(1e-7f, 0, 0), fallback);
}

TEST(LightPlacement, ADirectionJustAboveTheThresholdIsKept)
{
  expectDirection(glm::vec3(2e-6f, 0, 0), glm::vec3(1, 0, 0));
}

TEST(LightPlacement, AHugeDirectionIsUnitLengthAndPointsTheSameWay)
{
  expectDirection(glm::vec3(1e30f, 0, 0), glm::vec3(1, 0, 0));
  expectDirection(glm::vec3(0, -huge, 0), glm::vec3(0, -1, 0));
  expectDirection(glm::vec3(huge, huge, -huge), glm::normalize(glm::vec3(1, 1, -1)));
}

TEST(LightPlacement, ANonFiniteDirectionGivesTheFallback)
{
  expectDirection(glm::vec3(std::numeric_limits<float>::infinity(), 0, 0), fallback);
  expectDirection(glm::vec3(0, std::numeric_limits<float>::quiet_NaN(), 0), fallback);
}

TEST(LightPlacement, ALightUnderAnOverflowingParentIsPlacedOnlyWhileItsPositionIsFinite)
{
  const auto scene = fixtures::makeScene();
  const auto parent = addObject(scene, "Parent", glm::vec3(0), glm::vec3(1e30f));
  const auto child = addChildObject(scene, "Child", parent);
  transformOf(child)->setPosition(glm::vec3(1e30f, 0, 0));

  EXPECT_FALSE(canPlaceLight(LightType::point, transformOf(child)->getPosition()));
  EXPECT_FALSE(canPlaceLight(LightType::spot, transformOf(child)->getPosition()));
  EXPECT_TRUE(canPlaceLight(LightType::directional, transformOf(child)->getPosition()));

  transformOf(parent)->setScale(glm::vec3(1));

  EXPECT_TRUE(canPlaceLight(LightType::point, transformOf(child)->getPosition()));
  EXPECT_TRUE(canPlaceLight(LightType::spot, transformOf(child)->getPosition()));
}
