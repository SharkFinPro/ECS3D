#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "BindingContext.h"
#include "WorldBindings.h"

#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>
#include <string>
#include <vector>

static_assert(sizeof(ScriptQuery) == 80 && offsetof(ScriptQuery, origin) == 8 &&
              offsetof(ScriptQuery, direction) == 20 && offsetof(ScriptQuery, maxDistance) == 32 &&
              offsetof(ScriptQuery, rotation) == 36 && offsetof(ScriptQuery, halfExtents) == 48 &&
              offsetof(ScriptQuery, radius) == 60 && offsetof(ScriptQuery, height) == 64 &&
              offsetof(ScriptQuery, layerMask) == 68 && offsetof(ScriptQuery, shape) == 72 &&
              offsetof(ScriptQuery, includeTriggers) == 76);
static_assert(sizeof(ScriptQueryHit) == 64 && offsetof(ScriptQueryHit, point) == 4 &&
              offsetof(ScriptQueryHit, normal) == 16 && offsetof(ScriptQueryHit, uuid) == 28);

namespace {
  using namespace shapeFixtures;

  constexpr float tolerance = 2e-3f;

  ScriptQuery ray(const float x, const float y, const float z)
  {
    return { .ignoreUuid = "", .origin = { x, y, z }, .direction = { 1, 0, 0 }, .maxDistance = 100.0f,
             .layerMask = 0xFFFFFFFFu };
  }

  ScriptQuery shapeAt(const QueryShape::Kind kind, const float x)
  {
    ScriptQuery query = ray(x, 0, 0);
    query.shape = static_cast<int32_t>(kind);
    query.radius = 0.4f;
    query.height = 4.0f;
    query.halfExtents[0] = 0.75f;
    query.halfExtents[1] = 0.5f;
    query.halfExtents[2] = 0.25f;

    return query;
  }

  std::string uuidOf(const ScriptQueryHit& hit)
  {
    return { hit.uuid, sizeof(hit.uuid) };
  }

  std::string uuidOf(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  class WorldQueryBindingsTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      scene = fixtures::makeScene();
      BindingContext::setObjectManager(scene.objectManager.get());
      BindingContext::setShapeQueries({ .raycastAll = &SceneQueries::raycastAll,
                                        .shapeCast = &SceneQueries::shapeCast,
                                        .overlapShape = &SceneQueries::overlapShape });
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::setShapeQueries({});
    }

    std::vector<std::string> along(const ScriptQuery& query)
    {
      const ScriptQueryHit* hits = nullptr;
      const int32_t count = bindings.raycastAll(&query, &hits);
      std::vector<std::string> found;
      for (int32_t i = 0; i < count; ++i)
      {
        found.push_back(uuidOf(hits[i]));
      }

      return found;
    }

    std::vector<std::string> touching(const ScriptQuery& query)
    {
      const char* uuids = nullptr;
      const int32_t count = bindings.overlapShape(&query, &uuids);
      std::vector<std::string> found;
      for (int32_t i = 0; i < count; ++i)
      {
        found.emplace_back(uuids + i * 36, 36);
      }

      return found;
    }

    bool casts(const ScriptQuery& query)
    {
      ScriptQueryHit hit{};
      return bindings.shapeCast(&query, &hit);
    }

    fixtures::Scene scene;
    WorldBindings bindings = WorldBindingsProvider::getBindings();
  };
}

TEST_F(WorldQueryBindingsTest, RaycastAllReturnsManyHitsNearestFirst)
{
  std::vector<std::string> expected;
  for (int i = 0; i < 60; ++i)
  {
    expected.push_back(uuidOf(addBox(scene, { 5.0f + 3.0f * static_cast<float>(59 - i), 0, 0 })));
  }

  ScriptQuery query = ray(0, 0, 0);
  query.maxDistance = std::numeric_limits<float>::infinity();
  const ScriptQueryHit* hits = nullptr;

  ASSERT_EQ(bindings.raycastAll(&query, &hits), 60);
  for (int i = 0; i < 60; ++i)
  {
    EXPECT_EQ(uuidOf(hits[i]), expected[59 - i]);
    EXPECT_NEAR(hits[i].distance, 4.0f + 3.0f * static_cast<float>(i), tolerance);
  }
  EXPECT_NEAR(hits[0].point[0], 4.0f, tolerance);
  EXPECT_NEAR(hits[0].normal[0], -1.0f, tolerance);

  EXPECT_TRUE(along(ray(0, 50, 0)).empty());
}

TEST_F(WorldQueryBindingsTest, EachShapeCastsWithItsOwnSize)
{
  const auto box = addBox(scene, { 10, 0, 0 });
  const auto expectCast = [&](const ScriptQuery& query, const float distance)
  {
    ScriptQueryHit hit{};
    ASSERT_TRUE(bindings.shapeCast(&query, &hit));
    EXPECT_EQ(uuidOf(hit), uuidOf(box));
    EXPECT_NEAR(hit.distance, distance, tolerance);
    EXPECT_NEAR(hit.normal[0], -1.0f, tolerance);
  };

  expectCast(shapeAt(QueryShape::Kind::sphere, 0), 8.6f);
  expectCast(shapeAt(QueryShape::Kind::box, 0), 8.25f);
  expectCast(shapeAt(QueryShape::Kind::capsule, 0), 8.6f);

  // Turned about y, the box leads with its z half extent.
  ScriptQuery turned = shapeAt(QueryShape::Kind::box, 0);
  turned.rotation[1] = 90.0f;
  expectCast(turned, 8.75f);

  // Lying along x, the capsule reaches 2 ahead of its center.
  ScriptQuery lying = shapeAt(QueryShape::Kind::capsule, 0);
  lying.rotation[2] = 90.0f;
  expectCast(lying, 7.0f);

  ScriptQuery away = shapeAt(QueryShape::Kind::box, 0);
  away.direction[0] = -1.0f;
  EXPECT_FALSE(casts(away));
}

TEST_F(WorldQueryBindingsTest, EachShapeOverlapsWithItsOwnSize)
{
  const std::string middle = uuidOf(addBox(scene, { 0, 0, 0 }));
  const std::string above = uuidOf(addBox(scene, { 0, 2.5f, 0 }));
  const std::string beside = uuidOf(addBox(scene, { 1.6f, 0, 0 }));
  const std::string behind = uuidOf(addBox(scene, { 0, 0, 1.6f }));

  EXPECT_EQ(touching(shapeAt(QueryShape::Kind::sphere, 0)), std::vector<std::string>{ middle });
  EXPECT_EQ(touching(shapeAt(QueryShape::Kind::box, 0)), (std::vector<std::string>{ middle, beside }));
  EXPECT_EQ(touching(shapeAt(QueryShape::Kind::capsule, 0)), (std::vector<std::string>{ middle, above }));
  ScriptQuery turned = shapeAt(QueryShape::Kind::box, 0);
  turned.rotation[1] = 90.0f;
  EXPECT_EQ(touching(turned), (std::vector<std::string>{ middle, behind }));
  EXPECT_TRUE(touching(shapeAt(QueryShape::Kind::box, 30)).empty());
}

TEST_F(WorldQueryBindingsTest, LayersTriggersAndTheIgnoredObjectReachTheQuery)
{
  const auto plain = addBox(scene, { 5, 0, 0 });
  const auto trigger = addBox(scene, { 8, 0, 0 });
  trigger->getComponent<Collider>(ComponentType::collider)->setIsTrigger(true);
  const auto layered = addBox(scene, { 11, 0, 0 });
  layered->getComponent<Collider>(ComponentType::collider)->setLayer(4);
  const std::string self = uuidOf(plain);

  ScriptQuery query = ray(0, 0, 0);
  EXPECT_EQ(along(query), (std::vector<std::string>{ self, uuidOf(layered) }));
  query.includeTriggers = 1;
  EXPECT_EQ(along(query).size(), 3u);
  query.layerMask = 1u << 4u;
  EXPECT_EQ(along(query), std::vector<std::string>{ uuidOf(layered) });

  query = ray(0, 0, 0);
  query.ignoreUuid = self.c_str();
  EXPECT_EQ(along(query), std::vector<std::string>{ uuidOf(layered) });
  query = shapeAt(QueryShape::Kind::box, 5);
  EXPECT_TRUE(casts(query));
  EXPECT_EQ(touching(query).size(), 1u);
  query.ignoreUuid = self.c_str();
  EXPECT_TRUE(touching(query).empty());
  query.maxDistance = 1.0f;
  EXPECT_FALSE(casts(query));
}

TEST_F(WorldQueryBindingsTest, ADestroyedOrMalformedIgnoreUuidIgnoresNothing)
{
  const auto doomed = addBox(scene, { 20, 0, 0 });
  addBox(scene, { 5, 0, 0 });
  const std::string gone = uuidOf(doomed);
  scene.objectManager->removeObject(doomed);
  scene.objectManager->deleteObjectsMarkedForDeletion();

  for (const char* ignore : { gone.c_str(), "garbage", static_cast<const char*>(nullptr) })
  {
    ScriptQuery query = ray(0, 0, 0);
    query.ignoreUuid = ignore;
    EXPECT_EQ(along(query).size(), 1u);
    query = shapeAt(QueryShape::Kind::box, 5);
    query.ignoreUuid = ignore;
    EXPECT_EQ(touching(query).size(), 1u);
    EXPECT_TRUE(casts(query));
  }
}

TEST_F(WorldQueryBindingsTest, NonFiniteInputFindsNothing)
{
  addBox(scene, { 0, 0, 0 });
  const float nan = std::numeric_limits<float>::quiet_NaN();
  ASSERT_TRUE(casts(shapeAt(QueryShape::Kind::sphere, 0)));
  ASSERT_EQ(along(ray(-5, 0, 0)).size(), 1u);

  ScriptQuery query = ray(-5, 0, 0);
  query.origin[0] = nan;
  EXPECT_TRUE(along(query).empty());
  query = ray(-5, 0, 0);
  query.maxDistance = nan;
  EXPECT_TRUE(along(query).empty());
  query = shapeAt(QueryShape::Kind::sphere, 0);
  query.radius = std::numeric_limits<float>::infinity();
  EXPECT_FALSE(casts(query));
  EXPECT_TRUE(touching(query).empty());
  query = shapeAt(QueryShape::Kind::box, 0);
  query.rotation[0] = nan;
  EXPECT_FALSE(casts(query));
  EXPECT_TRUE(touching(query).empty());
}

TEST_F(WorldQueryBindingsTest, AQueryThatThrowsAnswersNothing)
{
  addBox(scene, { 0, 0, 0 });
  BindingContext::setShapeQueries({
    .raycastAll = [](ObjectManager&, const glm::vec3&, const glm::vec3&, float, const QueryFilter&,
                     std::vector<QueryHit>&) { throw std::runtime_error("boom"); },
    .shapeCast = [](ObjectManager&, const QueryShape&, const glm::vec3&, float, const QueryFilter&,
                    QueryHit&) -> bool { throw std::runtime_error("boom"); },
    .overlapShape = [](ObjectManager&, const QueryShape&, const QueryFilter&, std::vector<uuids::uuid>&)
    {
      throw std::runtime_error("boom");
    } });

  EXPECT_TRUE(along(ray(-5, 0, 0)).empty());
  EXPECT_FALSE(casts(shapeAt(QueryShape::Kind::box, 0)));
  EXPECT_TRUE(touching(shapeAt(QueryShape::Kind::box, 0)).empty());
}

// A scene preview points the bindings at a copy, whose terrain has no volume.
TEST_F(WorldQueryBindingsTest, APreviewQueriesItsOwnCopyAndMissesTerrainThere)
{
  const auto authored = addBox(scene, { 5, 0, 0 });
  const auto copy = fixtures::makeScene();
  const auto inCopy = addBox(copy, { 9, 0, 0 });
  const auto unloaded = fixtures::addObject(copy, "Ground", glm::vec3(0));
  unloaded->addComponent(std::make_shared<Terrain>());

  {
    const BindingContext::PreviewScope preview(*copy.objectManager);
    EXPECT_EQ(along(ray(0, 0, 0)), std::vector<std::string>{ uuidOf(inCopy) });
    EXPECT_TRUE(casts(shapeAt(QueryShape::Kind::box, 0)));
    EXPECT_EQ(touching(shapeAt(QueryShape::Kind::box, 9)), std::vector<std::string>{ uuidOf(inCopy) });
  }

  EXPECT_EQ(along(ray(0, 0, 0)), std::vector<std::string>{ uuidOf(authored) });
}

TEST_F(WorldQueryBindingsTest, NothingInjectedOrNoSceneFindsNothing)
{
  addBox(scene, { 0, 0, 0 });
  ASSERT_EQ(along(ray(-5, 0, 0)).size(), 1u);

  BindingContext::setShapeQueries({});
  EXPECT_TRUE(along(ray(-5, 0, 0)).empty());
  EXPECT_FALSE(casts(shapeAt(QueryShape::Kind::box, 0)));
  EXPECT_TRUE(touching(shapeAt(QueryShape::Kind::box, 0)).empty());

  BindingContext::setShapeQueries({ .raycastAll = &SceneQueries::raycastAll, .shapeCast = &SceneQueries::shapeCast,
                                    .overlapShape = &SceneQueries::overlapShape });
  BindingContext::setObjectManager(nullptr);
  EXPECT_TRUE(along(ray(-5, 0, 0)).empty());
  EXPECT_FALSE(casts(shapeAt(QueryShape::Kind::box, 0)));
  EXPECT_TRUE(touching(shapeAt(QueryShape::Kind::box, 0)).empty());
}
