#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "objects/ObjectJournal.h"
#include "objects/components/RigidBody.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace {
  using fixtures::makeScene;
  using fixtures::Scene;
  using namespace shapeFixtures;

  constexpr float tolerance = 2e-3f;
  constexpr float infinite = std::numeric_limits<float>::infinity();
  const glm::vec3 down{ 0, -1, 0 };
  const glm::vec3 up{ 0, 1, 0 };

  enum class Target { sphere, box, capsule, cylinder, hull, terrain };

  struct Placed {
    std::shared_ptr<Object> object;
    std::shared_ptr<terrain::TerrainVolume> volume;
    // Highest point, above which the probes start.
    glm::vec3 top;
  };

  Placed addTarget(const Scene& scene, const Target target)
  {
    if (target == Target::terrain)
    {
      const auto ground = addGround(scene);
      return { ground.object, ground.volume, { 30, terrainHeight, 30 } };
    }
    if (target == Target::box)
    {
      return { addBox(scene, glm::vec3(0)), nullptr, { 0, 1, 0 } };
    }

    const auto object = fixtures::addObject(scene, "Target", glm::vec3(0));
    switch (target)
    {
      case Target::sphere:
        fixtures::addSphereCollider(object, 1.0f);
        return { object, nullptr, { 0, 1, 0 } };
      case Target::capsule:
        fixtures::addCapsuleCollider(object, 1.0f, 4.0f);
        return { object, nullptr, { 0, 2, 0 } };
      case Target::cylinder:
        fixtures::addCylinderCollider(object, 1.0f, 2.0f);
        return { object, nullptr, { 0, 1, 0 } };
      default:
        object->addComponent(std::make_shared<ConvexMeshCollider>());
        return { object, nullptr, { 0, 1, 0 } };
    }
  }

  struct Probe {
    const char* name;
    QueryShape shape;
    // From its center to its lowest point.
    float reach;
  };

  std::vector<Probe> probes(const glm::vec3& center)
  {
    return { { "sphere", sphereShape(center), 0.5f }, { "box", boxShape(center), 0.5f },
             { "capsule", capsuleShape(center), 1.0f } };
  }

  void expectHit(const std::optional<QueryHit>& hit, const float distance, const glm::vec3& normal,
                 const float height)
  {
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, distance, tolerance);
    EXPECT_NEAR(glm::length(hit->normal), 1.0f, 1e-3f);
    EXPECT_GT(glm::dot(hit->normal, normal), 0.999f);
    EXPECT_NEAR(hit->point.y, height, 5e-3f);
  }
}

TEST(ShapeQueryTest, EveryShapeCastsDownOntoEveryCollider)
{
  for (const auto target : { Target::sphere, Target::box, Target::capsule, Target::cylinder, Target::hull,
                             Target::terrain })
  {
    const auto scene = makeScene();
    const auto placed = addTarget(scene, target);
    for (const auto& [name, shape, reach] : probes(placed.top + glm::vec3(0, 8, 0)))
    {
      SCOPED_TRACE(std::string(name) + " onto target " + std::to_string(static_cast<int>(target)));
      for (const float length : { 20.0f, 1.0e6f })
      {
        const auto hit = cast(scene, shape, down, length);
        expectHit(hit, 8.0f - reach, up, placed.top.y);
        EXPECT_EQ(hit.value_or(QueryHit{}).object, placed.object->getUUID());
      }

      EXPECT_FALSE(cast(scene, shape, down, 8.0f - reach - 0.05f).has_value());
      EXPECT_FALSE(cast(scene, shape, up).has_value()) << "behind the start";
    }
  }
}

TEST(ShapeQueryTest, AThinWallIsNotSkippedAtLongRange)
{
  const auto scene = makeScene();
  const auto wall = addBox(scene, { 1000, 0, 0 }, { 0.005f, 5, 5 });

  for (const auto& [name, shape, reach] : probes(glm::vec3(0)))
  {
    SCOPED_TRACE(name);
    const auto hit = cast(scene, shape, { 1, 0, 0 }, 1.0e6f);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, 1000.0f - 0.005f - 0.5f, tolerance);
    EXPECT_GT(-hit->normal.x, 0.999f);
  }
}

TEST(ShapeQueryTest, ACapsulePassesAGapWiderThanItAndIsStoppedByANarrowerOne)
{
  for (const float gap : { 1.2f, 0.8f })
  {
    const auto scene = makeScene();
    addBox(scene, { -1.0f - gap * 0.5f, 0, 5 });
    addBox(scene, { 1.0f + gap * 0.5f, 0, 5 });

    const auto hit = cast(scene, capsuleShape(glm::vec3(0), 0.5f, 1.0f), { 0, 0, 1 }, 20.0f);
    EXPECT_EQ(hit.has_value(), gap < 1.0f) << "gap " << gap;
    if (hit)
    {
      // The round side reaches the wall's inner corner later than the flat front would.
      EXPECT_NEAR(hit->distance, 4.0f - std::sqrt(0.25f - 0.16f), tolerance);
    }
  }
}

TEST(ShapeQueryTest, ARotatedBoxMeetsAFloorWithItsCorner)
{
  const auto scene = makeScene();
  addBox(scene, { 0, -1, 0 }, { 10, 1, 10 });

  const auto hit = cast(scene, boxShape({ 0, 5, 0 }, glm::vec3(1), { 0, 0, 45 }), down);
  expectHit(hit, 5.0f - std::sqrt(2.0f), up, 0.0f);
  ASSERT_TRUE(hit.has_value());
  EXPECT_NEAR(hit->point.x, 0.0f, 5e-3f);
}

TEST(ShapeQueryTest, ACastThatPassesBesideATargetMissesAndOneThatGrazesItHits)
{
  const auto scene = makeScene();
  const auto ball = fixtures::addObject(scene, "Ball", { 10, 0, 0 });
  fixtures::addSphereCollider(ball, 1.0f);

  for (const auto& shape : { sphereShape({ 0, 1.51f, 0 }), boxShape({ 0, 1.51f, 0 }),
                             capsuleShape({ 0, 2.01f, 0 }) })
  {
    EXPECT_FALSE(cast(scene, shape, { 1, 0, 0 }).has_value());
  }
  for (const auto& shape : { sphereShape({ 0, 1.49f, 0 }), boxShape({ 0, 1.49f, 0 }),
                             capsuleShape({ 0, 1.99f, 0 }) })
  {
    const auto hit = cast(scene, shape, { 1, 0, 0 });
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(glm::length(hit->normal), 1.0f, 1e-3f);
    EXPECT_LE(hit->normal.x, 0.02f) << "against the cast";
  }
}

TEST(ShapeQueryTest, AShapeThatStartsOverlappingHitsAtOnceWithTheNormalAgainstTheCast)
{
  const auto scene = makeScene();
  addBox(scene, glm::vec3(0));
  const auto ground = addGround(scene);

  for (const glm::vec3 center : { glm::vec3(0.5f, 1.2f, 0), glm::vec3(30, 9.8f, 30) })
  {
    for (const auto& [name, shape, reach] : probes(center))
    {
      SCOPED_TRACE(name);
      const auto hit = cast(scene, shape, { 3, 0, 0 });
      ASSERT_TRUE(hit.has_value());
      EXPECT_EQ(hit->distance, 0.0f);
      EXPECT_EQ(hit->normal, glm::vec3(-1, 0, 0));
      EXPECT_EQ(hit->point, center);
    }
  }
}

TEST(ShapeQueryTest, AShapeRestingExactlyOnAFloorHitsItWhenCastIntoIt)
{
  const auto scene = makeScene();
  addBox(scene, { 0, -1, 0 }, { 10, 1, 10 });
  const auto ground = addGround(scene);

  for (const glm::vec3 floor : { glm::vec3(0, 0, 0), glm::vec3(30, terrainHeight, 30) })
  {
    for (const auto& [name, shape, reach] : probes(glm::vec3(0)))
    {
      SCOPED_TRACE(std::string(name) + " at height " + std::to_string(floor.y));
      auto flush = shape;
      flush.center = floor + glm::vec3(0, reach, 0);
      const auto into = cast(scene, flush, down);
      ASSERT_TRUE(into.has_value());
      EXPECT_NEAR(into->distance, 0.0f, tolerance);
      EXPECT_GT(into->normal.y, 0.999f);

      // Sliding along the surface it rests on either counts as touching or meets nothing.
      const auto along = cast(scene, flush, { 1, 0, 0 }, 3.0f);
      EXPECT_TRUE(!along || along->distance == 0.0f);
    }
  }
}

TEST(ShapeQueryTest, LayersTriggersAndTheIgnoredBodyApplyAsForARay)
{
  const auto scene = makeScene();
  const auto body = fixtures::addObject(scene, "Body", { 3, 0, 0 });
  fixtures::addRigidBody(body);
  fixtures::addSphereCollider(body, 0.5f);
  const auto part = fixtures::addChildObject(scene, "Part", body);
  fixtures::transformOf(part)->setPosition({ 2, 0, 0 });
  fixtures::addSphereCollider(part, 0.5f);
  const auto trigger = addBox(scene, { 8, 0, 0 });
  trigger->getComponent<Collider>(ComponentType::collider)->setIsTrigger(true);
  const auto far = addBox(scene, { 12, 0, 0 });
  far->getComponent<Collider>(ComponentType::collider)->setLayer(4);

  const auto shape = sphereShape(glm::vec3(0));
  const auto first = [&](const QueryFilter& filter)
  {
    return cast(scene, shape, { 1, 0, 0 }, 100.0f, filter).value_or(QueryHit{}).object;
  };

  EXPECT_EQ(first({}), body->getUUID());
  EXPECT_EQ(first({ .ignoreObject = body->getUUID() }), far->getUUID());
  EXPECT_EQ(first({ .ignoreObject = body->getUUID(), .includeTriggers = true }), trigger->getUUID());
  EXPECT_EQ(first({ .layerMask = 1u << 4u }), far->getUUID());

  std::vector<QueryHit> all;
  SceneQueries::raycastAll(*scene.objectManager, glm::vec3(0), { 1, 0, 0 }, 100.0f,
                           { .ignoreObject = body->getUUID() }, all);
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].object, far->getUUID());

  const auto touched = overlapping(scene, boxShape({ 6, 0, 0 }, { 10, 1, 1 }), { .ignoreObject = body->getUUID() });
  EXPECT_EQ(touched, std::vector<uuids::uuid>{ far->getUUID() });
}

TEST(ShapeQueryTest, RaycastAllListsEveryObjectOnceNearestFirstWithTiesInListOrder)
{
  const auto scene = makeScene();
  const auto far = addBox(scene, { 20, 0, 0 });
  const auto tied = addBox(scene, { 5, 0, 0 });
  const auto alsoTied = addBox(scene, { 5, 0, 0 });
  addBox(scene, { -5, 0, 0 });
  const auto ball = fixtures::addObject(scene, "Ball", { 10, 0, 0 });
  fixtures::addSphereCollider(ball, 1.0f);

  std::vector<QueryHit> hits;
  SceneQueries::raycastAll(*scene.objectManager, glm::vec3(0), { 2, 0, 0 }, 100.0f, {}, hits);

  ASSERT_EQ(hits.size(), 4u);
  EXPECT_EQ(hits[0].object, tied->getUUID());
  EXPECT_EQ(hits[1].object, alsoTied->getUUID());
  EXPECT_EQ(hits[2].object, ball->getUUID());
  EXPECT_EQ(hits[3].object, far->getUUID());
  EXPECT_NEAR(hits[2].distance, 9.0f, tolerance);
  EXPECT_NEAR(hits[2].point.x, 9.0f, tolerance);
  EXPECT_NEAR(hits[2].normal.x, -1.0f, tolerance);
}

TEST(ShapeQueryTest, AnUnlimitedDistanceReachesWhatIsAheadAndStillMisses)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 10, 40, 30 });
  const auto ground = addGround(scene);
  const glm::vec3 start{ 0, 40, 30 };

  for (const float length : { infinite, std::numeric_limits<float>::max() })
  {
    for (const auto& [name, shape, reach] : probes(start))
    {
      SCOPED_TRACE(name);
      const auto ahead = cast(scene, shape, { 1, 0, 0 }, length);
      ASSERT_TRUE(ahead.has_value());
      EXPECT_EQ(ahead->object, box->getUUID());
      EXPECT_NEAR(ahead->distance, 8.5f, tolerance);
      const auto below = cast(scene, shape, down, length);
      ASSERT_TRUE(below.has_value());
      EXPECT_EQ(below->object, ground.object->getUUID());
      EXPECT_NEAR(below->distance, 30.0f - reach, tolerance);
      EXPECT_FALSE(cast(scene, shape, { -1, 0, 0 }, length).has_value());
      EXPECT_FALSE(cast(scene, shape, up, length).has_value());
    }

    for (const auto raycast : { &SceneQueries::raycast, &SceneQueries::raycastBruteForce })
    {
      uuids::uuid object;
      glm::vec3 point;
      glm::vec3 normal;
      float distance = 0.0f;
      ASSERT_TRUE(raycast(*scene.objectManager, start, down, length, 0xFFFFFFFFu, {}, object, point, normal,
                          distance, false));
      EXPECT_EQ(object, ground.object->getUUID());
      EXPECT_NEAR(distance, 30.0f, tolerance);
    }

    std::vector<QueryHit> hits;
    SceneQueries::raycastAll(*scene.objectManager, start, { 1, 0, 0 }, length, {}, hits);
    SceneQueries::raycastAll(*scene.objectManager, start, down, length, {}, hits);
    SceneQueries::raycastAll(*scene.objectManager, start, up, length, {}, hits);
    ASSERT_EQ(hits.size(), 2u);
    EXPECT_EQ(hits[0].object, box->getUUID());
    EXPECT_EQ(hits[1].object, ground.object->getUUID());
    EXPECT_NEAR(hits[1].distance, 30.0f, tolerance);
  }
}

TEST(ShapeQueryTest, ABoxOrCapsuleOverlapIsJudgedByItsShapeNotItsBounds)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, glm::vec3(0));
  const std::vector<uuids::uuid> hit{ box->getUUID() };

  // Turned 45 degrees about z, the probe's bounds cover the box's corner well before the probe does.
  EXPECT_TRUE(overlapping(scene, boxShape({ 1.9f, 1.9f, 0 }, glm::vec3(1), { 0, 0, 45 })).empty());
  EXPECT_EQ(overlapping(scene, boxShape({ 1.6f, 1.6f, 0 }, glm::vec3(1), { 0, 0, 45 })), hit);
  EXPECT_TRUE(overlapping(scene, capsuleShape({ 2.0f, 2.0f, 0 }, 0.5f, 2.0f, { 0, 0, 45 })).empty());
  EXPECT_EQ(overlapping(scene, capsuleShape({ 1.25f, 1.25f, 0 }, 0.5f, 2.0f, { 0, 0, 45 })), hit);
}

TEST(ShapeQueryTest, ASphereOverlapsExactlyWhatOverlapSphereDoes)
{
  const auto scene = makeScene();
  addBox(scene, glm::vec3(0));
  const auto ground = addGround(scene);

  for (const float x : { 0.0f, 1.7f, 2.0f, 30.0f })
  {
    for (const float radius : { 0.5f, 1.0f, 40.0f })
    {
      std::vector<uuids::uuid> expected;
      SceneQueries::overlapSphere(*scene.objectManager, { x, 1.2f, x }, radius, 0xFFFFFFFFu, {}, expected);
      EXPECT_EQ(overlapping(scene, sphereShape({ x, 1.2f, x }, radius)), expected);
    }
  }
}

TEST(ShapeQueryTest, BoxesAndCapsulesOverlapTerrainTheyReachInto)
{
  const auto scene = makeScene();
  const auto ground = addGround(scene);
  const std::vector<uuids::uuid> hit{ ground.object->getUUID() };

  EXPECT_EQ(overlapping(scene, boxShape({ 30, 10.4f, 30 })), hit);
  EXPECT_TRUE(overlapping(scene, boxShape({ 30, 10.6f, 30 })).empty());
  EXPECT_EQ(overlapping(scene, capsuleShape({ 30, 10.9f, 30 })), hit);
  EXPECT_TRUE(overlapping(scene, capsuleShape({ 30, 11.1f, 30 })).empty());
}

TEST(ShapeQueryTest, ACastCrossesALongStretchOfTerrainAtASlant)
{
  const auto scene = makeScene();
  const auto ground = addGround(scene);

  for (const auto& [name, shape, reach] : probes({ 10, 30, 30 }))
  {
    SCOPED_TRACE(name);
    const glm::vec3 direction{ 5, -1, 0 };
    const auto hit = cast(scene, shape, direction, 1.0e6f);
    expectHit(hit, (20.0f - reach) * glm::length(direction), up, terrainHeight);
  }
}

TEST(ShapeQueryTest, ATurnedTerrainIsCastOntoAlongItsOwnUp)
{
  const auto scene = makeScene();
  const auto ground = addGround(scene);
  fixtures::transformOf(ground.object)->setRotation({ 0, 0, 90 });

  // Local up is now world -x, and the surface the plane x = -terrainHeight.
  for (const auto& [name, shape, reach] : probes({ -30, 30, 30 }))
  {
    SCOPED_TRACE(name);
    const float across = shape.kind == QueryShape::Kind::capsule ? 0.5f : reach;
    const auto hit = cast(scene, shape, { 1, 0, 0 });
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, 30.0f - terrainHeight - across, tolerance);
    EXPECT_LT(hit->normal.x, -0.999f);
    EXPECT_NEAR(hit->point.x, -terrainHeight, 5e-3f);
  }
}

TEST(ShapeQueryTest, ShapesLargerThanTheTerrainsDistanceBandStillLandOnIt)
{
  const auto scene = makeScene();
  const auto ground = addGround(scene);

  for (const auto& shape : { sphereShape({ 40, 40, 40 }, 10.0f), boxShape({ 40, 40, 40 }, glm::vec3(10)) })
  {
    const auto hit = cast(scene, shape, down);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, 20.0f, tolerance);
    EXPECT_GT(hit->normal.y, 0.999f);
  }
}

TEST(ShapeQueryTest, ACastDoesNotLeapAWallThatTheFieldBesideItDoesNotShow)
{
  const auto scene = makeScene();
  const auto wall = addHeightfield(scene, 40, 1.0f, [](const int x, const int) { return x == 20 ? 20.0f : 2.0f; });

  for (const float from : { 4.0f, 5.37f, 8.9f, 11.0f })
  {
    for (const auto& [name, shape, reach] : probes({ from, 8, 20 }))
    {
      SCOPED_TRACE(name);
      QueryShape thin = shape;
      thin.radius = std::min(thin.radius, 0.1f);
      thin.halfExtents = glm::min(thin.halfExtents, glm::vec3(0.1f));
      thin.halfHeight = std::min(thin.halfHeight, 0.3f);

      QueryShape dense = thin;
      float first = -1.0f;
      for (int i = 0; i < 2000 && first < 0.0f; ++i)
      {
        dense.center.x = from + 0.01f * static_cast<float>(i);
        first = overlapping(scene, dense).empty() ? -1.0f : 0.01f * static_cast<float>(i);
      }
      ASSERT_GT(first, 0.0f);

      const auto hit = cast(scene, thin, { 1, 0, 0 }, 40.0f);
      ASSERT_TRUE(hit.has_value()) << from;
      EXPECT_EQ(hit->object, wall.object->getUUID());
      EXPECT_NEAR(hit->distance, first, 0.02f) << from;
      EXPECT_LT(hit->normal.x, -0.5f);
    }
  }
}

TEST(ShapeQueryTest, ASphereWiderThanTheBandStopsOnASlope)
{
  const auto scene = makeScene();
  const auto slope = addHeightfield(scene, 64, 1.0f, [](const int x, const int) { return static_cast<float>(x); });
  const glm::vec3 up45 = glm::normalize(glm::vec3(-1, 1, 0));

  for (const float radius : { 3.5f, 5.0f, 10.0f })
  {
    SCOPED_TRACE(radius);
    const auto hit = cast(scene, sphereShape({ 30, 60, 30 }, radius), down);
    ASSERT_TRUE(hit.has_value());
    // The sphere rests on the plane y = x with its center radius from it.
    EXPECT_NEAR(hit->distance, 30.0f - radius * std::sqrt(2.0f), 0.25f);
    EXPECT_GT(glm::dot(hit->normal, up45), 0.99f);
    EXPECT_NEAR(hit->point.y - hit->point.x, 0.0f, 0.5f);
  }
}

// Turned about two axes, the beam reaches further down the terrain's own y than the inverse turn would say.
TEST(ShapeQueryTest, ABeamCastAtTiltedTerrainIsReadInTheTerrainsOwnSpace)
{
  const auto scene = makeScene();
  const auto ground = addHeightfield(scene, 48, 1.0f, [](int, int) { return 8.0f; });
  const auto transform = fixtures::transformOf(ground.object);
  transform->setRotation({ 0, 45, 45 });
  const glm::quat turn = transform->getOrientation();

  const glm::vec3 start = turn * glm::vec3(24, 36, 24);
  const glm::vec3 down = turn * glm::vec3(0, -1, 0);
  auto beam = boxShape(start, { 20, 0.2f, 0.2f });

  float first = 0.0f;
  while (first < 30.0f && overlapping(scene, beam).empty())
  {
    first += 0.01f;
    beam.center = start + down * first;
  }
  beam.center = start;

  const auto hit = cast(scene, beam, down, 32.0f);
  ASSERT_TRUE(hit.has_value());
  EXPECT_NEAR(hit->distance, first, 0.05f);
}

TEST(ShapeQueryTest, QueriesLeaveTheJournalAlone)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, glm::vec3(0));
  const auto ground = addGround(scene);
  for (const auto& [name, shape, reach] : probes({ 0, 5, 0 }))
  {
    cast(scene, shape, down);
  }

  const auto before = objectJournal::position();
  for (const auto& [name, shape, reach] : probes({ 30, 20, 30 }))
  {
    cast(scene, shape, down);
    overlapping(scene, shape);
  }
  EXPECT_EQ(objectJournal::position(), before);

  fixtures::transformOf(box)->setPosition({ 1, 0, 0 });
  EXPECT_GT(objectJournal::position(), before);
}

TEST(ShapeQueryTest, BadInputAnswersNothing)
{
  const auto scene = makeScene();
  addBox(scene, glm::vec3(0));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const glm::vec3 start{ 0, 5, 0 };
  ASSERT_TRUE(cast(scene, sphereShape(start), down).has_value());

  EXPECT_FALSE(cast(scene, sphereShape(start), glm::vec3(0)).has_value());
  EXPECT_FALSE(cast(scene, sphereShape(start), { nan, -1, 0 }).has_value());
  EXPECT_FALSE(cast(scene, sphereShape(start), { 0, -infinite, 0 }).has_value());
  EXPECT_FALSE(cast(scene, sphereShape(start), down, -1.0f).has_value());
  EXPECT_FALSE(cast(scene, sphereShape(start), down, nan).has_value());
  EXPECT_FALSE(cast(scene, sphereShape(start), down, -infinite).has_value());

  const std::vector<QueryShape> unsound{
    sphereShape(glm::vec3(0), 0.0f),
    sphereShape(glm::vec3(0), -1.0f),
    sphereShape(glm::vec3(0), infinite),
    sphereShape({ nan, 0, 0 }),
    boxShape(glm::vec3(0), { 1, 0, 1 }),
    boxShape(glm::vec3(0), { 1, nan, 1 }),
    boxShape(glm::vec3(0), glm::vec3(1), { nan, 0, 0 }),
    capsuleShape(glm::vec3(0), 0.0f),
    capsuleShape(glm::vec3(0), 0.5f, -1.0f),
    capsuleShape(glm::vec3(0), 0.5f, std::numeric_limits<float>::max()),
  };
  for (const auto& shape : unsound)
  {
    EXPECT_FALSE(cast(scene, shape, down).has_value());
    EXPECT_TRUE(overlapping(scene, shape).empty());
  }

  std::vector<QueryHit> hits;
  SceneQueries::raycastAll(*scene.objectManager, { nan, 0, 0 }, down, 10.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, glm::vec3(0), 10.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, down, -1.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, down, nan, {}, hits);
  EXPECT_TRUE(hits.empty());
}
