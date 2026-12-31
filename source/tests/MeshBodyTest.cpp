#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "TestScene.h"
#include "collisions/MeshBody.h"
#include "objects/Object.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <array>

namespace {
  using collisions::detail::MeshBody;
  using fixtures::expectNear;

  constexpr float tolerance = 2e-3f;
  const glm::vec3 up(0, 1, 0);

  // An edge along z in the y = 0 plane, the near side of a floor that reaches toward -x.
  const glm::vec3 first(0, 0, -5);
  const glm::vec3 second(0, 0, 5);
  const glm::vec3 apex(-4, 0, 0);
}

TEST(MeshBody, AMovingSphereIsCaughtWhereItComesNearASegment)
{
  auto scene = fixtures::makeScene();
  const auto sphere = fixtures::addSphereCollider(fixtures::addObject(scene, "Sphere", { 0, 3, 0 }), 0.5f);
  const auto body = MeshBody::of(*sphere);
  ASSERT_TRUE(body.has_value());

  const auto hit = body->cast(first, second, glm::vec3(0), { 0, -5, 0 }, 0.05f);

  ASSERT_TRUE(hit.has_value());
  EXPECT_NEAR(hit->fraction, 0.49f, 0.02f);
  EXPECT_NEAR(3.0f - 5.0f * hit->fraction - 0.5f, hit->gap, tolerance);
  expectNear(hit->normal, up, tolerance);
  EXPECT_FALSE(body->cast(first, second, glm::vec3(0), { 0, -1, 0 }, 0.05f).has_value());
}

TEST(MeshBody, ABoxAcrossAnEdgeIsPushedUpAndNeverDownIntoTheFloor)
{
  auto scene = fixtures::makeScene();
  // Sunk 0.1 into the floor and reaching 0.5 past its edge: straight down off the segment would be shortest.
  const auto box = fixtures::addBoxCollider(fixtures::addObject(scene, "Box", { -0.5f, 0.3f, 0 }, { 1, 0.4f, 1 }));
  const auto body = MeshBody::of(*box);
  ASSERT_TRUE(body.has_value());

  const auto overlap = body->overlapOf(first, second, up, { 1, 0, 0 }, apex);

  ASSERT_TRUE(overlap.has_value());
  expectNear(overlap->normal, up, tolerance);
  EXPECT_NEAR(overlap->gap, -0.1f, tolerance);
}

TEST(MeshBody, ClearsTellsAPushThatFreesATriangleFromOneThatDoesNot)
{
  auto scene = fixtures::makeScene();
  const auto box = fixtures::addBoxCollider(fixtures::addObject(scene, "Box", { -1, 0.9f, 0 }));
  const auto body = MeshBody::of(*box);
  ASSERT_TRUE(body.has_value());
  const std::array triangle{ first, second, apex };

  EXPECT_NEAR(body->gapTo(triangle, { 0, 0.3f, 0 }), 0.2f, tolerance);
  EXPECT_TRUE(body->clears(triangle, { 0, 0.101f, 0 }, { 0, 0.2f, 0 }, 1e-3f));
  EXPECT_FALSE(body->clears(triangle, { 0, 0.05f, 0 }, { 1, 0, 0 }, 1e-3f));
}

TEST(MeshBody, ACylinderStandingOnItsCapGivesItsWholeRim)
{
  auto scene = fixtures::makeScene();
  const auto cylinder = fixtures::addCylinderCollider(fixtures::addObject(scene, "Cylinder", { 0, 1, 0 }), 1.0f, 2.0f);
  const auto body = MeshBody::of(*cylinder);
  ASSERT_TRUE(body.has_value());

  const auto rim = body->feature(up);

  ASSERT_EQ(rim.size(), 16u);
  for (const auto& point : rim)
  {
    EXPECT_NEAR(point.y, 0.0f, tolerance);
    EXPECT_NEAR(glm::length(glm::vec3(point.x, 0, point.z)), 1.0f, tolerance);
  }
}
