#include <gtest/gtest.h>

#include "objects/components/RotationConvention.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <random>

namespace {
  // The furthest an axis lands under one orientation from where it lands under the other.
  [[nodiscard]] float apart(const glm::quat& a, const glm::quat& b)
  {
    float furthest = 0.0f;
    for (const glm::vec3 axis : { glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, 0, 1) })
    {
      furthest = std::max(furthest, glm::distance(a * axis, b * axis));
    }

    return furthest;
  }
}

// At and beside yaw +/-90, each a few rounding steps off, as a body that has turned there tick by tick is.
TEST(RotationConvention, EulerAnglesKeepTheOrientationNearTheLock)
{
  std::mt19937 engine(1);
  const auto rounding = [&engine]
  {
    return 6e-8f * (static_cast<float>(engine() % 9u) - 4.0f);
  };

  float worst = 0.0f;
  for (const float yaw : { -90.0f, -89.99f, -89.5f, -89.0f, 89.0f, 89.5f, 89.99f, 90.0f })
  {
    for (int x = 0; x < 360; x += 3)
    {
      for (int z = 0; z < 360; z += 7)
      {
        glm::quat turned =
          glm::angleAxis(glm::radians(static_cast<float>(z)), glm::vec3(0, 0, 1)) *
          glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) *
          glm::angleAxis(glm::radians(static_cast<float>(x)), glm::vec3(1, 0, 0));
        turned.w += rounding();
        turned.x += rounding();
        turned.y += rounding();
        turned.z += rounding();

        worst = std::max(worst, apart(turned, eulerDegreesToQuat(quatToEulerDegrees(turned))));
      }
    }
  }

  EXPECT_LT(worst, 1e-3f);
}

// Any x would do there, but another one each time would make the angles jump while a gizmo is dragged.
TEST(RotationConvention, EulerAnglesKeepXAtTheLock)
{
  for (const float yaw : { -90.0f, 90.0f })
  {
    const glm::vec3 angles = quatToEulerDegrees(eulerDegreesToQuat({ 30, yaw, 0 }));

    EXPECT_NEAR(angles.x, 30.0f, 0.1f);
    EXPECT_NEAR(angles.y, yaw, 0.1f);
    EXPECT_NEAR(angles.z, 0.0f, 0.1f);
  }
}
