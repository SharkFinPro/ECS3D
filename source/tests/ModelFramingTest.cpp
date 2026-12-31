#include <gtest/gtest.h>

#include "ModelFraming.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <limits>

namespace {
  constexpr float tolerance = 1e-4f;

  glm::vec3 placed(const modelFraming::Placement& placement, const glm::vec3& point)
  {
    return point * placement.scale + placement.position;
  }

  void expectNear(const glm::vec3& value, const glm::vec3& expected)
  {
    EXPECT_NEAR(value.x, expected.x, tolerance);
    EXPECT_NEAR(value.y, expected.y, tolerance);
    EXPECT_NEAR(value.z, expected.z, tolerance);
  }

  void expectFramed(const glm::vec3& min, const glm::vec3& max)
  {
    const auto placement = modelFraming::place(min, max);

    expectNear(placed(placement, min) + placed(placement, max), glm::vec3(0.0f));
    EXPECT_NEAR(glm::length(placed(placement, max)), modelFraming::radius, tolerance);
  }
}

TEST(ModelFramingTest, AnOffCenterBoxLandsCenteredWithTheFramingRadius)
{
  const auto placement = modelFraming::place({ 1.0f, 2.0f, 3.0f }, { 3.0f, 6.0f, 7.0f });

  EXPECT_NEAR(placement.scale, 1.0f / 3.0f, tolerance);
  expectNear(placed(placement, { 2.0f, 4.0f, 5.0f }), glm::vec3(0.0f));
  expectFramed({ 1.0f, 2.0f, 3.0f }, { 3.0f, 6.0f, 7.0f });
}

TEST(ModelFramingTest, TinyHugeAndFlatModelsAreScaledToTheSameSize)
{
  expectFramed(glm::vec3(-1e-6f), glm::vec3(3e-6f));
  expectFramed(glm::vec3(-1e30f), glm::vec3(3e30f));
  expectFramed({ -5.0f, 0.0f, -5.0f }, { 5.0f, 0.0f, 5.0f });
}

TEST(ModelFramingTest, ABoxWithNoSizeIsOnlyCentered)
{
  const auto placement = modelFraming::place(glm::vec3(4.0f), glm::vec3(4.0f));

  EXPECT_FLOAT_EQ(placement.scale, 1.0f);
  expectNear(placement.position, glm::vec3(-4.0f));
}

TEST(ModelFramingTest, UnusableBoundsLeaveTheModelAsItIs)
{
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float inf = std::numeric_limits<float>::infinity();

  for (const auto& [min, max] : { std::pair{ glm::vec3(nan), glm::vec3(1.0f) },
                                  std::pair{ glm::vec3(0.0f), glm::vec3(1.0f, inf, 1.0f) },
                                  std::pair{ glm::vec3(inf), glm::vec3(-inf) },
                                  std::pair{ glm::vec3(2.0f), glm::vec3(1.0f) } })
  {
    const auto placement = modelFraming::place(min, max);

    EXPECT_FLOAT_EQ(placement.scale, 1.0f);
    expectNear(placement.position, glm::vec3(0.0f));
  }
}

TEST(ModelFramingTest, TheFramedSphereFitsTheFieldOfView)
{
  for (const float fov : { 20.0f, 45.0f, 90.0f })
  {
    const float distance = modelFraming::framingDistance(fov);
    const float halfAngle = glm::degrees(std::asin(modelFraming::radius / distance));

    EXPECT_LT(halfAngle, fov * 0.5f);
    EXPECT_GT(halfAngle, fov * 0.4f);
  }
}

TEST(ModelFramingTest, TheKeyLightTravelsAwayFromTheCameraDownAndToTheRight)
{
  const glm::vec3 direction = modelFraming::keyLightDirection({ 0.0f, 0.0f, 3.0f }, glm::vec3(0.0f));

  EXPECT_NEAR(glm::length(direction), 1.0f, tolerance);
  EXPECT_LT(direction.z, 0.0f);
  EXPECT_LT(direction.y, 0.0f);
  EXPECT_GT(direction.x, 0.0f);

  const glm::vec3 turned = modelFraming::keyLightDirection({ 3.0f, 0.0f, 0.0f }, glm::vec3(0.0f));
  EXPECT_LT(turned.x, 0.0f);
  EXPECT_LT(turned.z, 0.0f);

  EXPECT_NEAR(glm::length(modelFraming::keyLightDirection({ 0.0f, 3.0f, 0.0f }, glm::vec3(0.0f))), 1.0f, tolerance);
  expectNear(modelFraming::keyLightDirection(glm::vec3(1.0f), glm::vec3(1.0f)), { 0.0f, -1.0f, 0.0f });
}
