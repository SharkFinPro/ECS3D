#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "queries/SceneQueries.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>
#include <uuid.h>

namespace {
  constexpr uint32_t allLayers = 0xFFFFFFFFu;
  constexpr float tolerance = 1e-4f;

  using fixtures::addObject;

  struct Hit {
    uuids::uuid object;
    glm::vec3 point{ 0.0f };
    glm::vec3 normal{ 0.0f };
    float distance = 0.0f;
  };

  // A cylinder of radius 0.5 and full height 2 at the origin: flat caps at y = -1 and 1.
  std::shared_ptr<Object> addCylinder(const fixtures::Scene& scene, const glm::vec3& rotation = glm::vec3(0))
  {
    const auto object = addObject(scene, "Cylinder", { 0, 0, 0 });
    fixtures::transformOf(object)->setRotation(rotation);
    fixtures::addCylinderCollider(object, 0.5f, 2.0f);

    return object;
  }

  bool castRay(const fixtures::Scene& scene, const glm::vec3& origin, const glm::vec3& direction,
               const float maxDistance, Hit& hit, const uuids::uuid& ignoreObject = {})
  {
    return SceneQueries::raycast(*scene.objectManager, origin, direction, maxDistance, allLayers, ignoreObject,
                                 hit.object, hit.point, hit.normal, hit.distance);
  }

  std::vector<uuids::uuid> overlaps(const fixtures::Scene& scene, const glm::vec3& center, const float radius)
  {
    std::vector<uuids::uuid> results;
    SceneQueries::overlapSphere(*scene.objectManager, center, radius, allLayers, {}, results);

    return results;
  }

  void expectNear(const char* what, const glm::vec3& actual, const glm::vec3& expected)
  {
    fixtures::expectNear(what, actual, expected, tolerance);
  }
}

TEST(CylinderSceneQuery, ARayAcrossTheSideHitsItWithAnOutwardNormal)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = addCylinder(scene);

  Hit hit;
  ASSERT_TRUE(castRay(scene, { 5, 0, 0 }, { -1, 0, 0 }, 100.0f, hit));

  EXPECT_EQ(hit.object, cylinder->getUUID());
  EXPECT_NEAR(hit.distance, 4.5f, tolerance);
  expectNear("point", hit.point, { 0.5f, 0, 0 });
  expectNear("normal", hit.normal, { 1, 0, 0 });
}

TEST(CylinderSceneQuery, ARayDownTheAxisHitsTheFlatCapAtTheTop)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene);

  Hit hit;
  ASSERT_TRUE(castRay(scene, { 0, 5, 0 }, { 0, -1, 0 }, 100.0f, hit));

  EXPECT_NEAR(hit.distance, 4.0f, tolerance);
  expectNear("point", hit.point, { 0, 1, 0 });
  expectNear("normal", hit.normal, { 0, 1, 0 });
}

TEST(CylinderSceneQuery, AnOffCenterRayParallelToTheAxisHitsTheCapOnlyWithinTheRadius)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene);

  // A capsule would be met lower on its round cap; the flat cap is at y = 1 across the whole disc.
  Hit hit;
  ASSERT_TRUE(castRay(scene, { 0.4f, 5, 0 }, { 0, -1, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 4.0f, tolerance);
  expectNear("point", hit.point, { 0.4f, 1, 0 });
  expectNear("normal", hit.normal, { 0, 1, 0 });

  EXPECT_FALSE(castRay(scene, { 0.6f, 5, 0 }, { 0, -1, 0 }, 100.0f, hit));
}

TEST(CylinderSceneQuery, ARayLevelWithTheCapEdgeHitsTheSideAndOneAboveItMisses)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene);

  // A capsule's round cap would curve away here; the cylinder's side runs straight up to y = 1.
  Hit hit;
  ASSERT_TRUE(castRay(scene, { 5, 0.9f, 0 }, { -1, 0, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 4.5f, tolerance);
  expectNear("point", hit.point, { 0.5f, 0.9f, 0 });
  expectNear("normal", hit.normal, { 1, 0, 0 });

  EXPECT_FALSE(castRay(scene, { 5, 1.1f, 0 }, { -1, 0, 0 }, 100.0f, hit));
}

TEST(CylinderSceneQuery, ARayAboveShortOfOrAwayFromTheCylinderMissesWhileOneAtItHits)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene);

  Hit hit;
  EXPECT_FALSE(castRay(scene, { 5, 1.2f, 0 }, { -1, 0, 0 }, 100.0f, hit));
  EXPECT_FALSE(castRay(scene, { 5, 0, 0 }, { -1, 0, 0 }, 4.0f, hit));
  EXPECT_FALSE(castRay(scene, { 5, 0, 0 }, { 1, 0, 0 }, 100.0f, hit));

  // Positive control: the same origin, long enough and aimed at it.
  EXPECT_TRUE(castRay(scene, { 5, 0, 0 }, { -1, 0, 0 }, 5.0f, hit));
}

TEST(CylinderSceneQuery, ARayStartedInsideReportsContactAtItsOrigin)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene);

  Hit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 1, 0, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 0.0f, tolerance);

  // Along the axis from inside, the side is never crossed but the origin is already in contact.
  ASSERT_TRUE(castRay(scene, { 0.2f, 0, 0 }, { 0, 1, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 0.0f, tolerance);
  expectNear("normal", hit.normal, { 0, -1, 0 });

  // Positive control: the same parallel ray from beyond the bottom meets the cap, and one outside the radius misses.
  ASSERT_TRUE(castRay(scene, { 0.2f, -5, 0 }, { 0, 1, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 4.0f, tolerance);
  expectNear("cap normal", hit.normal, { 0, -1, 0 });

  EXPECT_FALSE(castRay(scene, { 0.8f, 0, 0 }, { 0, 1, 0 }, 100.0f, hit));
}

TEST(CylinderSceneQuery, ADiagonalRayMeetsTheCapOrTheSideWhicheverItReachesFirst)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene);

  // Direction (-3, -4, 0) / 5 from (2.1, 4, 0) reaches y = 1 at x = -0.15 before it reaches x = 0.5 (at y = 1.87).
  Hit hit;
  ASSERT_TRUE(castRay(scene, { 2.1f, 4, 0 }, { -3, -4, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 3.75f, tolerance);
  expectNear("cap point", hit.point, { -0.15f, 1, 0 });
  expectNear("cap normal", hit.normal, { 0, 1, 0 });

  // From (2.1, 2, 0) the same direction reaches x = 0.5 at y = -0.133, inside the side's height.
  ASSERT_TRUE(castRay(scene, { 2.1f, 2, 0 }, { -3, -4, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 8.0f / 3.0f, tolerance);
  expectNear("side point", hit.point, { 0.5f, -2.0f / 15.0f, 0 });
  expectNear("side normal", hit.normal, { 1, 0, 0 });
}

TEST(CylinderSceneQuery, ATurnedCylinderIsHitWhereItNowLies)
{
  const auto scene = fixtures::makeScene();
  addCylinder(scene, { 0, 0, 90 });

  // Lying along x: its side is met from above, and its flat cap from the end.
  Hit hit;
  ASSERT_TRUE(castRay(scene, { 0, 5, 0 }, { 0, -1, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 4.5f, tolerance);
  expectNear("normal", hit.normal, { 0, 1, 0 });

  ASSERT_TRUE(castRay(scene, { 5, 0, 0 }, { -1, 0, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 4.0f, tolerance);
  expectNear("normal", hit.normal, { 1, 0, 0 });
}

TEST(CylinderSceneQuery, TheNearestOfACylinderAndABoxWins)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = addCylinder(scene);
  const auto box = fixtures::addBoxCollider(addObject(scene, "Box", { 10, 0, 0 }));

  Hit hit;
  ASSERT_TRUE(castRay(scene, { 20, 0, 0 }, { -1, 0, 0 }, 100.0f, hit));
  EXPECT_EQ(hit.object, box->getOwner()->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, tolerance);

  // From the other side the cylinder is in front of the box.
  ASSERT_TRUE(castRay(scene, { -5, 0, 0 }, { 1, 0, 0 }, 100.0f, hit));
  EXPECT_EQ(hit.object, cylinder->getUUID());
}

TEST(CylinderSceneQuery, TheIgnoredObjectIsNotHit)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = addCylinder(scene);

  Hit hit;
  EXPECT_FALSE(castRay(scene, { 5, 0, 0 }, { -1, 0, 0 }, 100.0f, hit, cylinder->getUUID()));

  // Positive control: nothing ignored.
  ASSERT_TRUE(castRay(scene, { 5, 0, 0 }, { -1, 0, 0 }, 100.0f, hit));
  EXPECT_EQ(hit.object, cylinder->getUUID());
}

TEST(CylinderSceneQuery, ASphereOverlapsBesideTheSideAboveTheCapAndAtTheRim)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = addCylinder(scene);
  const std::vector<uuids::uuid> expected{ cylinder->getUUID() };

  EXPECT_EQ(overlaps(scene, { 0.9f, 0, 0 }, 0.5f), expected);
  EXPECT_EQ(overlaps(scene, { 0, 1.4f, 0 }, 0.5f), expected);
  EXPECT_EQ(overlaps(scene, { 0.6f, 1.1f, 0 }, 0.2f), expected);
}

TEST(CylinderSceneQuery, ASphereBeyondTheRimTheSideOrTheBottomDoesNotOverlap)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = addCylinder(scene);
  const std::vector<uuids::uuid> expected{ cylinder->getUUID() };

  // 0.4 out and 0.4 up from the rim is 0.566 away: within reach of an infinite cylinder or slab, not of this one.
  EXPECT_TRUE(overlaps(scene, { 0.9f, 1.4f, 0 }, 0.5f).empty());
  EXPECT_TRUE(overlaps(scene, { 1.2f, 0, 0 }, 0.5f).empty());
  EXPECT_TRUE(overlaps(scene, { 0, -1.6f, 0 }, 0.5f).empty());

  // Positive controls: each a little closer.
  EXPECT_EQ(overlaps(scene, { 0.9f, 1.2f, 0 }, 0.5f), expected);
  EXPECT_EQ(overlaps(scene, { 0.95f, 0, 0 }, 0.5f), expected);
  EXPECT_EQ(overlaps(scene, { 0, -1.4f, 0 }, 0.5f), expected);
}
