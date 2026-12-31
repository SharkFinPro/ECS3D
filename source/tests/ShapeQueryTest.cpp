#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "objects/ObjectJournal.h"
#include "objects/components/RigidBody.h"

#include <glm/geometric.hpp>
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

  std::vector<QueryShape> shapes(const glm::vec3& center)
  {
    return { sphereShape(center), boxShape(center), capsuleShape(center) };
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

TEST(ShapeQueryTest, QueriesLeaveTheJournalAlone)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, glm::vec3(0));
  const auto ground = addGround(scene);
  for (const auto& shape : shapes({ 0, 5, 0 }))
  {
    overlapping(scene, shape);
  }

  const auto before = objectJournal::position();
  for (const auto& shape : shapes({ 30, 20, 30 }))
  {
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
  ASSERT_FALSE(overlapping(scene, sphereShape(glm::vec3(0))).empty());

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
    EXPECT_TRUE(overlapping(scene, shape).empty());
  }

  std::vector<QueryHit> hits;
  SceneQueries::raycastAll(*scene.objectManager, start, down, 10.0f, {}, hits);
  ASSERT_EQ(hits.size(), 1u);
  hits.clear();
  SceneQueries::raycastAll(*scene.objectManager, { nan, 0, 0 }, down, 10.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, glm::vec3(0), 10.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, down, -1.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, down, nan, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, down, -infinite, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, { 0, -infinite, 0 }, 10.0f, {}, hits);
  SceneQueries::raycastAll(*scene.objectManager, start, { nan, -1, 0 }, 10.0f, {}, hits);
  EXPECT_TRUE(hits.empty());
}
