#include <gtest/gtest.h>

#include "TestScene.h"

#include "animation/BoneTransform.h"

#include <cmath>

namespace {
  const float half = std::sqrt(0.5f);
  // Quarter turns about y and z.
  const glm::quat quarterY{half, 0.0f, half, 0.0f};
  const glm::quat quarterZ{half, 0.0f, 0.0f, half};

  void expectRotation(const glm::quat& actual, const glm::quat& expected)
  {
    // A quaternion and its negative are one rotation.
    EXPECT_NEAR(std::abs(glm::dot(actual, expected)), 1.0f, 1e-5f);
    EXPECT_NEAR(glm::length(actual), 1.0f, 1e-5f);
  }

  void expectTransform(const BoneTransform& actual, const BoneTransform& expected)
  {
    expectRotation(actual.rotation, expected.rotation);
    fixtures::expectNear(actual.translation, expected.translation);
    EXPECT_NEAR(actual.scale, expected.scale, 1e-5f);
  }
}

TEST(BoneTransform, ComposeScalesRotatesThenTranslates)
{
  const BoneTransform parent{.rotation = quarterZ, .translation = {1.0f, 2.0f, 3.0f}, .scale = 2.0f};
  const BoneTransform local{.rotation = quarterY, .translation = {4.0f, 5.0f, 6.0f}, .scale = 3.0f};

  // (4, 5, 6) doubled is (8, 10, 12), a quarter turn about z makes it (-10, 8, 12).
  expectTransform(compose(parent, local),
                  {.rotation = {0.5f, -0.5f, 0.5f, 0.5f}, .translation = {-9.0f, 10.0f, 15.0f}, .scale = 6.0f});
}

TEST(BoneTransform, InverseUndoesATransformFromBothSides)
{
  const BoneTransform transform{.rotation = glm::angleAxis(0.7f, glm::vec3(0.6f, 0.0f, 0.8f)),
                                .translation = {1.0f, -2.0f, 3.0f},
                                .scale = 2.5f};

  expectTransform(compose(transform, inverse(transform)), {});
  expectTransform(compose(inverse(transform), transform), {});
}
