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

  // A triangle of floor in the y = 0 plane, its near edge along z at x = 0.
  const glm::vec3 first(0, 0, -5);
  const glm::vec3 second(0, 0, 5);
  const glm::vec3 apex(-4, 0, 0);
}

TEST(MeshBody, ARoundBodysNearestPointOnATriangleIsFoundByItsFormula)
{
  auto scene = fixtures::makeScene();
  const auto sphere = fixtures::addSphereCollider(fixtures::addObject(scene, "Sphere", { 0.6f, 0.8f, 0 }), 0.5f);
  const auto body = MeshBody::of(*sphere);
  ASSERT_TRUE(body.has_value());

  const auto nearest = body->closest(std::array{ first, second, apex });

  ASSERT_TRUE(nearest.has_value());
  EXPECT_NEAR(nearest->distance, 0.5f, tolerance);
  expectNear(nearest->normal, { 0.6f, 0.8f, 0 }, tolerance);
  expectNear(nearest->point, { 0, 0, 0 }, tolerance);
}

TEST(MeshBody, ABoxThatCrossesATriangleHasNoDirectionFromItsNearestPoint)
{
  auto scene = fixtures::makeScene();
  const auto apart = fixtures::addBoxCollider(fixtures::addObject(scene, "Apart", { -1, 1.2f, 0 }));
  const auto across = fixtures::addBoxCollider(fixtures::addObject(scene, "Across", { -1, 0.9f, 0 }));

  const auto nearest = MeshBody::of(*apart)->closest(std::array{ first, second, apex });

  ASSERT_TRUE(nearest.has_value());
  EXPECT_NEAR(nearest->distance, 0.2f, tolerance);
  expectNear(nearest->normal, up, tolerance);
  EXPECT_FALSE(MeshBody::of(*across)->closest(std::array{ first, second, apex }).has_value());
}

TEST(MeshBody, ACylinderStandingOnItsCapGivesItsWholeRim)
{
  auto scene = fixtures::makeScene();
  const auto cylinder = fixtures::addCylinderCollider(fixtures::addObject(scene, "Cylinder", { 0, 1, 0 }), 1.0f, 2.0f);
  auto body = MeshBody::of(*cylinder);
  ASSERT_TRUE(body.has_value());

  const auto rim = body->feature(up);

  ASSERT_EQ(rim.size(), 16u);
  for (const auto& point : rim)
  {
    EXPECT_NEAR(point.y, 0.0f, tolerance);
    EXPECT_NEAR(glm::length(glm::vec3(point.x, 0, point.z)), 1.0f, tolerance);
  }
}
