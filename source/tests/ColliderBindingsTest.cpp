#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "bindings/ColliderBindings.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "queries/SceneQueries.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>
#include <assets/AssetRegistry.h>
#include <assets/PhysicsMaterial.h>
#include <nlohmann/json.hpp>
#include <vector>

namespace {
  // Builds a scene with one box-collider object, one sphere-collider object, and one object with no
  // collider at all, and points BindingContext at it - the same setup ScriptSystem does each tick.
  class ColliderBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();

      m_boxObject = fixtures::addObject(m_scene, "Box");
      m_box = fixtures::addBoxCollider(m_boxObject);

      m_sphereObject = fixtures::addObject(m_scene, "Sphere");
      m_sphere = fixtures::addSphereCollider(m_sphereObject, 1.0f);

      m_capsuleObject = fixtures::addObject(m_scene, "Capsule");
      m_capsule = fixtures::addCapsuleCollider(m_capsuleObject, 0.5f, 2.0f);

      m_cylinderObject = fixtures::addObject(m_scene, "Cylinder");
      m_cylinder = fixtures::addCylinderCollider(m_cylinderObject, 0.5f, 2.0f);

      m_bareObject = fixtures::addObject(m_scene, "Bare");

      BindingContext::setObjectManager(m_scene.objectManager.get());

      m_bindings = ColliderBindingsProvider::getBindings();
    }

    void TearDown() override
    {
      // Drains whatever this test queued, so the next test's edit-count assertions start from empty.
      static_cast<void>(BindingContext::takeComponentEdits());
      BindingContext::setObjectManager(nullptr);
    }

    static std::string uuidOf(const std::shared_ptr<Object>& object)
    {
      return uuids::to_string(object->getUUID());
    }

    fixtures::Scene m_scene;
    std::shared_ptr<Object> m_boxObject;
    std::shared_ptr<BoxCollider> m_box;
    std::shared_ptr<Object> m_sphereObject;
    std::shared_ptr<SphereCollider> m_sphere;
    std::shared_ptr<Object> m_capsuleObject;
    std::shared_ptr<CapsuleCollider> m_capsule;
    std::shared_ptr<Object> m_cylinderObject;
    std::shared_ptr<CylinderCollider> m_cylinder;
    std::shared_ptr<Object> m_bareObject;
    ColliderBindings m_bindings{};
  };
}

TEST_F(ColliderBindingsTest, GetShapeNamesEachColliderAndNoneOtherwise)
{
  EXPECT_EQ(m_bindings.getShape(uuidOf(m_boxObject).c_str()), 1);
  EXPECT_EQ(m_bindings.getShape(uuidOf(m_sphereObject).c_str()), 2);
  EXPECT_EQ(m_bindings.getShape(uuidOf(m_capsuleObject).c_str()), 3);

  // Positive control alongside the negative cases below: a real box and a real sphere each report their
  // own shape, so "0" for the other cases reflects an absent collider rather than a broken query.
  EXPECT_EQ(m_bindings.getShape(uuidOf(m_bareObject).c_str()), 0);
  EXPECT_EQ(m_bindings.getShape("not-a-uuid"), 0);
  EXPECT_EQ(m_bindings.getShape(uuids::to_string(objectManagerFixtures::unknownUUID()).c_str()), 0);
}

TEST_F(ColliderBindingsTest, GetShapeNamesACylinder)
{
  const auto cylinderObject = fixtures::addObject(m_scene, "Cylinder");
  fixtures::addCylinderCollider(cylinderObject, 0.5f, 1.0f);

  EXPECT_EQ(m_bindings.getShape(uuidOf(cylinderObject).c_str()), 6);
  EXPECT_EQ(m_bindings.getShape(uuidOf(m_capsuleObject).c_str()), 3);
}

TEST_F(ColliderBindingsTest, GetShapeNamesAStaticMesh)
{
  const auto meshObject = fixtures::addObject(m_scene, "Mesh");
  meshObject->addComponent(std::make_shared<StaticMeshCollider>());

  EXPECT_EQ(m_bindings.getShape(uuidOf(meshObject).c_str()), 7);
}

TEST_F(ColliderBindingsTest, AStaticMeshHasItsOffsetAndVertexCount)
{
  const auto meshObject = fixtures::addObject(m_scene, "Mesh");
  const auto collider = std::make_shared<StaticMeshCollider>();
  meshObject->addComponent(collider);
  const auto uuid = uuidOf(meshObject);

  uint32_t count = 7;
  ASSERT_TRUE(m_bindings.getStaticMeshVertexCount(uuid.c_str(), &count));
  EXPECT_EQ(count, 0u);
  ASSERT_TRUE(collider->setMesh({ { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0 } }, { 0, 1, 2 }));
  ASSERT_TRUE(m_bindings.getStaticMeshVertexCount(uuid.c_str(), &count));
  EXPECT_EQ(count, 3u);

  EXPECT_TRUE(m_bindings.setStaticMeshOffset(uuid.c_str(), 1.0f, 2.0f, 3.0f));
  float x = 0, y = 0, z = 0;
  ASSERT_TRUE(m_bindings.getStaticMeshOffset(uuid.c_str(), &x, &y, &z));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(1.0f, 2.0f, 3.0f));

  const auto edits = BindingContext::takeComponentEdits();
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, meshObject->getUUID());

  // An offset the collider drops records nothing.
  EXPECT_TRUE(m_bindings.setStaticMeshOffset(uuid.c_str(), std::numeric_limits<float>::infinity(), 0.0f, 0.0f));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // Another shape is refused.
  const auto boxUUID = uuidOf(m_boxObject);
  EXPECT_FALSE(m_bindings.getStaticMeshOffset(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.setStaticMeshOffset(boxUUID.c_str(), 5.0f, 5.0f, 5.0f));
  EXPECT_FALSE(m_bindings.getStaticMeshVertexCount(boxUUID.c_str(), &count));
  EXPECT_EQ(count, 3u);
}

TEST_F(ColliderBindingsTest, GetShapeNamesATerrain)
{
  const auto terrainObject = fixtures::addObject(m_scene, "Terrain");
  terrainObject->addComponent(std::make_shared<Terrain>());
  const auto terrainUUID = uuidOf(terrainObject);

  EXPECT_EQ(m_bindings.getShape(terrainUUID.c_str()), 5);
  EXPECT_TRUE(m_bindings.has(terrainUUID.c_str()));

  // A real box still reports its own shape, so 5 belongs to the terrain.
  EXPECT_EQ(m_bindings.getShape(uuidOf(m_boxObject).c_str()), 1);
}

TEST_F(ColliderBindingsTest, HasIsTrueOnlyForARealCollider)
{
  EXPECT_TRUE(m_bindings.has(uuidOf(m_boxObject).c_str()));
  EXPECT_TRUE(m_bindings.has(uuidOf(m_sphereObject).c_str()));
  EXPECT_TRUE(m_bindings.has(uuidOf(m_capsuleObject).c_str()));

  EXPECT_FALSE(m_bindings.has(uuidOf(m_bareObject).c_str()));
  EXPECT_FALSE(m_bindings.has("not-a-uuid"));
  EXPECT_FALSE(m_bindings.has(uuids::to_string(objectManagerFixtures::unknownUUID()).c_str()));
}

TEST_F(ColliderBindingsTest, SetIsTriggerAtRuntimeTakesTheColliderOutOfSceneQueries)
{
  const auto boxUUID = uuidOf(m_boxObject);
  const auto overlapsBox = [this]
  {
    std::vector<uuids::uuid> results;
    SceneQueries::overlapSphere(*m_scene.objectManager, { 0, 0, 0 }, 0.5f, 0xFFFFFFFFu, {}, results);

    return std::ranges::find(results, m_boxObject->getUUID()) != results.end();
  };

  EXPECT_TRUE(overlapsBox());
  EXPECT_TRUE(m_bindings.setIsTrigger(boxUUID.c_str(), true));
  EXPECT_FALSE(overlapsBox());
  EXPECT_TRUE(m_bindings.setIsTrigger(boxUUID.c_str(), false));
  EXPECT_TRUE(overlapsBox());
}

TEST_F(ColliderBindingsTest, CommonFieldsRoundTripThroughEitherShape)
{
  const auto boxUUID = uuidOf(m_boxObject);

  EXPECT_FALSE(m_bindings.getIsTrigger(boxUUID.c_str()));
  EXPECT_TRUE(m_bindings.setIsTrigger(boxUUID.c_str(), true));
  EXPECT_TRUE(m_bindings.getIsTrigger(boxUUID.c_str()));
  EXPECT_TRUE(m_box->isTrigger());

  EXPECT_EQ(m_bindings.getLayer(boxUUID.c_str()), 0u);
  EXPECT_TRUE(m_bindings.setLayer(boxUUID.c_str(), 5u));
  EXPECT_EQ(m_bindings.getLayer(boxUUID.c_str()), 5u);
  EXPECT_EQ(m_box->getLayer(), 5u);

  // The setter's own clamp (Collider::setLayer) still applies through the binding.
  EXPECT_TRUE(m_bindings.setLayer(boxUUID.c_str(), 999u));
  EXPECT_EQ(m_bindings.getLayer(boxUUID.c_str()), 31u);

  EXPECT_EQ(m_bindings.getMask(boxUUID.c_str()), 0xFFFFFFFFu);
  EXPECT_TRUE(m_bindings.setMask(boxUUID.c_str(), 0x1u));
  EXPECT_EQ(m_bindings.getMask(boxUUID.c_str()), 0x1u);
  EXPECT_EQ(m_box->getMask(), 0x1u);
}

TEST_F(ColliderBindingsTest, BouncinessRoundTripsClampsAndRecordsOnlyARealChange)
{
  const auto boxUUID = uuidOf(m_boxObject);

  EXPECT_EQ(m_bindings.getBounciness(boxUUID.c_str()), 0.0f);
  EXPECT_TRUE(m_bindings.setBounciness(boxUUID.c_str(), 3.0f));
  EXPECT_EQ(m_bindings.getBounciness(boxUUID.c_str()), 1.0f);
  EXPECT_EQ(m_box->getBounciness(), 1.0f);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_TRUE(m_bindings.setBounciness(boxUUID.c_str(), 1.0f));
  EXPECT_TRUE(m_bindings.setBounciness(boxUUID.c_str(), std::numeric_limits<float>::quiet_NaN()));
  EXPECT_EQ(m_box->getBounciness(), 1.0f);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, ATerrainOrAMissingColliderRefusesBounciness)
{
  const auto terrainObject = fixtures::addObject(m_scene, "Terrain");
  terrainObject->addComponent(std::make_shared<Terrain>());

  for (const auto& uuid : { uuidOf(terrainObject), uuidOf(m_bareObject) })
  {
    EXPECT_FALSE(m_bindings.setBounciness(uuid.c_str(), 0.5f));
    EXPECT_EQ(m_bindings.getBounciness(uuid.c_str()), 0.0f);
  }

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, CommonFieldsOnAnObjectWithNoColliderAreNeutralAndRefuseToSet)
{
  const auto bareUUID = uuidOf(m_bareObject);

  EXPECT_FALSE(m_bindings.getIsTrigger(bareUUID.c_str()));
  EXPECT_EQ(m_bindings.getLayer(bareUUID.c_str()), 0u);
  EXPECT_EQ(m_bindings.getMask(bareUUID.c_str()), 0u);

  EXPECT_FALSE(m_bindings.setIsTrigger(bareUUID.c_str(), true));
  EXPECT_FALSE(m_bindings.setLayer(bareUUID.c_str(), 3u));
  EXPECT_FALSE(m_bindings.setMask(bareUUID.c_str(), 0x1u));

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, BoxOffsetAndSizeRoundTripAndIgnoreNonFiniteInput)
{
  const auto boxUUID = uuidOf(m_boxObject);

  float x = -1, y = -1, z = -1;
  ASSERT_TRUE(m_bindings.getBoxOffset(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 0.0f);
  EXPECT_FLOAT_EQ(y, 0.0f);
  EXPECT_FLOAT_EQ(z, 0.0f);

  EXPECT_TRUE(m_bindings.setBoxOffset(boxUUID.c_str(), 1.0f, 2.0f, 3.0f));
  ASSERT_TRUE(m_bindings.getBoxOffset(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 1.0f);
  EXPECT_FLOAT_EQ(y, 2.0f);
  EXPECT_FLOAT_EQ(z, 3.0f);

  // BoxCollider::setPosition drops non-finite input; the offset from just above must survive untouched.
  const auto nan = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(m_bindings.setBoxOffset(boxUUID.c_str(), nan, 9.0f, 9.0f));
  ASSERT_TRUE(m_bindings.getBoxOffset(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 1.0f);
  EXPECT_FLOAT_EQ(y, 2.0f);
  EXPECT_FLOAT_EQ(z, 3.0f);

  ASSERT_TRUE(m_bindings.getBoxSize(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 1.0f);
  EXPECT_FLOAT_EQ(y, 1.0f);
  EXPECT_FLOAT_EQ(z, 1.0f);

  EXPECT_TRUE(m_bindings.setBoxSize(boxUUID.c_str(), 2.0f, 3.0f, 4.0f));
  ASSERT_TRUE(m_bindings.getBoxSize(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 2.0f);
  EXPECT_FLOAT_EQ(y, 3.0f);
  EXPECT_FLOAT_EQ(z, 4.0f);
}

TEST_F(ColliderBindingsTest, SphereOffsetAndRadiusRoundTripAndIgnoreNonFiniteInput)
{
  const auto sphereUUID = uuidOf(m_sphereObject);

  float x = -1, y = -1, z = -1;
  ASSERT_TRUE(m_bindings.getSphereOffset(sphereUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 0.0f);
  EXPECT_FLOAT_EQ(y, 0.0f);
  EXPECT_FLOAT_EQ(z, 0.0f);

  EXPECT_TRUE(m_bindings.setSphereOffset(sphereUUID.c_str(), 4.0f, 5.0f, 6.0f));
  ASSERT_TRUE(m_bindings.getSphereOffset(sphereUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, 4.0f);
  EXPECT_FLOAT_EQ(y, 5.0f);
  EXPECT_FLOAT_EQ(z, 6.0f);

  float radius = -1;
  ASSERT_TRUE(m_bindings.getSphereRadius(sphereUUID.c_str(), &radius));
  EXPECT_FLOAT_EQ(radius, 1.0f);

  EXPECT_TRUE(m_bindings.setSphereRadius(sphereUUID.c_str(), 2.5f));
  ASSERT_TRUE(m_bindings.getSphereRadius(sphereUUID.c_str(), &radius));
  EXPECT_FLOAT_EQ(radius, 2.5f);

  // SphereCollider::setRadius drops non-finite input the same way the box setters do.
  const auto nan = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(m_bindings.setSphereRadius(sphereUUID.c_str(), nan));
  ASSERT_TRUE(m_bindings.getSphereRadius(sphereUUID.c_str(), &radius));
  EXPECT_FLOAT_EQ(radius, 2.5f);
}

TEST_F(ColliderBindingsTest, BoxAccessorsFailSafelyOnASphereCollider)
{
  const auto sphereUUID = uuidOf(m_sphereObject);
  const auto boxUUID = uuidOf(m_boxObject);

  float x = -7, y = -7, z = -7;
  EXPECT_FALSE(m_bindings.getBoxOffset(sphereUUID.c_str(), &x, &y, &z));
  // Out params are left untouched on a refused get.
  EXPECT_FLOAT_EQ(x, -7.0f);
  EXPECT_FLOAT_EQ(y, -7.0f);
  EXPECT_FLOAT_EQ(z, -7.0f);

  EXPECT_FALSE(m_bindings.setBoxOffset(sphereUUID.c_str(), 1.0f, 1.0f, 1.0f));
  EXPECT_FALSE(m_bindings.getBoxSize(sphereUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.setBoxSize(sphereUUID.c_str(), 1.0f, 1.0f, 1.0f));

  // The sphere's own state is untouched by the refused box calls above.
  EXPECT_EQ(m_sphere->getLocalPosition(), glm::vec3(0));
  EXPECT_FLOAT_EQ(m_sphere->getLocalRadius(), 1.0f);

  // Positive control: the same accessor pair succeeds on the collider it actually matches.
  EXPECT_TRUE(m_bindings.getBoxOffset(boxUUID.c_str(), &x, &y, &z));
  EXPECT_TRUE(m_bindings.setBoxOffset(boxUUID.c_str(), 1.0f, 1.0f, 1.0f));
}

TEST_F(ColliderBindingsTest, SphereAccessorsFailSafelyOnABoxCollider)
{
  const auto boxUUID = uuidOf(m_boxObject);
  const auto sphereUUID = uuidOf(m_sphereObject);

  float x = -7, y = -7, z = -7;
  EXPECT_FALSE(m_bindings.getSphereOffset(boxUUID.c_str(), &x, &y, &z));
  EXPECT_FLOAT_EQ(x, -7.0f);
  EXPECT_FLOAT_EQ(y, -7.0f);
  EXPECT_FLOAT_EQ(z, -7.0f);

  EXPECT_FALSE(m_bindings.setSphereOffset(boxUUID.c_str(), 1.0f, 1.0f, 1.0f));

  float radius = -7;
  EXPECT_FALSE(m_bindings.getSphereRadius(boxUUID.c_str(), &radius));
  EXPECT_FLOAT_EQ(radius, -7.0f);
  EXPECT_FALSE(m_bindings.setSphereRadius(boxUUID.c_str(), 9.0f));

  // The box's own state is untouched by the refused sphere calls above.
  EXPECT_EQ(m_box->getLocalPosition(), glm::vec3(0));
  EXPECT_EQ(m_box->getLocalScale(), glm::vec3(1));

  // Positive control: the same accessor pair succeeds on the collider it actually matches.
  EXPECT_TRUE(m_bindings.getSphereRadius(sphereUUID.c_str(), &radius));
  EXPECT_TRUE(m_bindings.setSphereRadius(sphereUUID.c_str(), 2.0f));
}

TEST_F(ColliderBindingsTest, EachSuccessfulSetRecordsExactlyOneComponentEdit)
{
  const auto boxUUID = uuidOf(m_boxObject);

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  EXPECT_TRUE(m_bindings.setBoxOffset(boxUUID.c_str(), 1.0f, 0.0f, 0.0f));

  const auto edits = BindingContext::takeComponentEdits();
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, m_boxObject->getUUID());
  EXPECT_EQ(edits[0].second, m_box);

  // Draining above emptied the buffer, so the getter/refused-set cases that follow start from empty.
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, ANonFiniteSetIsAcceptedButRecordsNoComponentEdit)
{
  const auto boxUUID = uuidOf(m_boxObject);
  const auto sphereUUID = uuidOf(m_sphereObject);
  const auto nan = std::numeric_limits<float>::quiet_NaN();

  // The component setter behind each of these silently drops non-finite input and leaves its value
  // untouched, so the binding must not queue a no-op edit even though it returns true (shape matched).
  EXPECT_TRUE(m_bindings.setBoxOffset(boxUUID.c_str(), nan, 0.0f, 0.0f));
  EXPECT_TRUE(m_bindings.setBoxSize(boxUUID.c_str(), nan, 1.0f, 1.0f));
  EXPECT_TRUE(m_bindings.setSphereOffset(sphereUUID.c_str(), nan, 0.0f, 0.0f));
  EXPECT_TRUE(m_bindings.setSphereRadius(sphereUUID.c_str(), nan));

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // Positive control: the same accessors with finite input on the same objects do record, so the empty
  // result above reflects the non-finite no-op rather than these setters never recording at all.
  EXPECT_TRUE(m_bindings.setBoxOffset(boxUUID.c_str(), 1.0f, 0.0f, 0.0f));
  EXPECT_FALSE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, EveryFiniteSetterRecordsExactlyOneEditForItsComponent)
{
  const auto hullObject = fixtures::addObject(m_scene, "Hull");
  const auto hull = std::make_shared<ConvexMeshCollider>();
  hullObject->addComponent(hull);

  const auto box = uuidOf(m_boxObject);
  const auto sphere = uuidOf(m_sphereObject);
  const auto capsule = uuidOf(m_capsuleObject);
  const auto cylinder = uuidOf(m_cylinderObject);
  const auto hullUUID = uuidOf(hullObject);

  struct Case {
    const char* name;
    std::function<bool()> set;
    uuids::uuid object;
    std::shared_ptr<Component> component;
  };
  const std::vector<Case> cases = {
    { "setIsTrigger", [&] { return m_bindings.setIsTrigger(box.c_str(), true); }, m_boxObject->getUUID(), m_box },
    { "setLayer", [&] { return m_bindings.setLayer(box.c_str(), 5u); }, m_boxObject->getUUID(), m_box },
    { "setMask", [&] { return m_bindings.setMask(box.c_str(), 0x1u); }, m_boxObject->getUUID(), m_box },
    { "setBoxOffset", [&] { return m_bindings.setBoxOffset(box.c_str(), 1.0f, 2.0f, 3.0f); },
      m_boxObject->getUUID(), m_box },
    { "setBoxSize", [&] { return m_bindings.setBoxSize(box.c_str(), 2.0f, 3.0f, 4.0f); },
      m_boxObject->getUUID(), m_box },
    { "setSphereOffset", [&] { return m_bindings.setSphereOffset(sphere.c_str(), 1.0f, 2.0f, 3.0f); },
      m_sphereObject->getUUID(), m_sphere },
    { "setSphereRadius", [&] { return m_bindings.setSphereRadius(sphere.c_str(), 2.5f); },
      m_sphereObject->getUUID(), m_sphere },
    { "setCapsuleOffset", [&] { return m_bindings.setCapsuleOffset(capsule.c_str(), 1.0f, 2.0f, 3.0f); },
      m_capsuleObject->getUUID(), m_capsule },
    { "setCapsuleRadius", [&] { return m_bindings.setCapsuleRadius(capsule.c_str(), 0.75f); },
      m_capsuleObject->getUUID(), m_capsule },
    { "setCapsuleHeight", [&] { return m_bindings.setCapsuleHeight(capsule.c_str(), 3.0f); },
      m_capsuleObject->getUUID(), m_capsule },
    { "setCylinderOffset", [&] { return m_bindings.setCylinderOffset(cylinder.c_str(), 1.0f, 2.0f, 3.0f); },
      m_cylinderObject->getUUID(), m_cylinder },
    { "setCylinderRadius", [&] { return m_bindings.setCylinderRadius(cylinder.c_str(), 0.75f); },
      m_cylinderObject->getUUID(), m_cylinder },
    { "setCylinderHeight", [&] { return m_bindings.setCylinderHeight(cylinder.c_str(), 3.0f); },
      m_cylinderObject->getUUID(), m_cylinder },
    { "setConvexMeshOffset", [&] { return m_bindings.setConvexMeshOffset(hullUUID.c_str(), 1.0f, 2.0f, 3.0f); },
      hullObject->getUUID(), hull }
  };

  ASSERT_TRUE(BindingContext::takeComponentEdits().empty());
  for (const auto& entry : cases)
  {
    SCOPED_TRACE(entry.name);

    EXPECT_TRUE(entry.set());

    const auto edits = BindingContext::takeComponentEdits();
    EXPECT_EQ(edits.size(), 1u);
    if (edits.size() == 1u)
    {
      EXPECT_EQ(edits[0].first, entry.object);
      EXPECT_EQ(edits[0].second, entry.component);
    }
  }
}

TEST_F(ColliderBindingsTest, ALayerClampedToItsAlreadyStoredValueRecordsNoEditButADifferentClampDoes)
{
  const auto boxUUID = uuidOf(m_boxObject);

  // Positive control: the first clamp changes the stored layer from 0 to 31, so it records.
  EXPECT_TRUE(m_bindings.setLayer(boxUUID.c_str(), 999u));
  EXPECT_EQ(m_bindings.getLayer(boxUUID.c_str()), 31u);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  // The same out-of-range request now clamps to the value already stored (31), so it records nothing.
  EXPECT_TRUE(m_bindings.setLayer(boxUUID.c_str(), 999u));
  EXPECT_EQ(m_bindings.getLayer(boxUUID.c_str()), 31u);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // A request that resolves to a different value than the one stored records again.
  EXPECT_TRUE(m_bindings.setLayer(boxUUID.c_str(), 7u));
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ColliderBindingsTest, AGetOrARefusedSetRecordsNoComponentEdit)
{
  const auto boxUUID = uuidOf(m_boxObject);
  const auto sphereUUID = uuidOf(m_sphereObject);
  const auto bareUUID = uuidOf(m_bareObject);

  float x = 0, y = 0, z = 0, radius = 0;
  static_cast<void>(m_bindings.getBoxOffset(boxUUID.c_str(), &x, &y, &z));
  static_cast<void>(m_bindings.getIsTrigger(boxUUID.c_str()));
  static_cast<void>(m_bindings.getLayer(boxUUID.c_str()));
  static_cast<void>(m_bindings.getMask(boxUUID.c_str()));

  // Refused: wrong shape, missing collider, unknown uuid.
  static_cast<void>(m_bindings.setSphereRadius(boxUUID.c_str(), 2.0f));
  static_cast<void>(m_bindings.setBoxOffset(sphereUUID.c_str(), 1.0f, 1.0f, 1.0f));
  static_cast<void>(m_bindings.setIsTrigger(bareUUID.c_str(), true));
  static_cast<void>(m_bindings.setLayer("not-a-uuid", 1u));
  static_cast<void>(m_bindings.getSphereRadius(bareUUID.c_str(), &radius));

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, CapsuleAccessorsRoundTripAndIgnoreNonFiniteInput)
{
  const auto capsuleUUID = uuidOf(m_capsuleObject);

  float x = 0, y = 0, z = 0, radius = 0, height = 0;
  ASSERT_TRUE(m_bindings.getCapsuleOffset(capsuleUUID.c_str(), &x, &y, &z));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(0.0f));
  ASSERT_TRUE(m_bindings.getCapsuleRadius(capsuleUUID.c_str(), &radius));
  EXPECT_EQ(radius, 0.5f);
  ASSERT_TRUE(m_bindings.getCapsuleHeight(capsuleUUID.c_str(), &height));
  EXPECT_EQ(height, 2.0f);

  EXPECT_TRUE(m_bindings.setCapsuleOffset(capsuleUUID.c_str(), 1.0f, 2.0f, 3.0f));
  EXPECT_TRUE(m_bindings.setCapsuleRadius(capsuleUUID.c_str(), 0.75f));
  EXPECT_TRUE(m_bindings.setCapsuleHeight(capsuleUUID.c_str(), 3.0f));
  EXPECT_EQ(m_capsule->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(m_capsule->getLocalRadius(), 0.75f);
  EXPECT_EQ(m_capsule->getLocalHeight(), 3.0f);

  const auto nan = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(m_bindings.setCapsuleOffset(capsuleUUID.c_str(), nan, 0.0f, 0.0f));
  EXPECT_TRUE(m_bindings.setCapsuleRadius(capsuleUUID.c_str(), nan));
  EXPECT_TRUE(m_bindings.setCapsuleHeight(capsuleUUID.c_str(), nan));
  EXPECT_EQ(m_capsule->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(m_capsule->getLocalRadius(), 0.75f);
  EXPECT_EQ(m_capsule->getLocalHeight(), 3.0f);
}

TEST_F(ColliderBindingsTest, CapsuleAccessorsFailSafelyOnOtherShapes)
{
  const auto boxUUID = uuidOf(m_boxObject);
  const auto bareUUID = uuidOf(m_bareObject);

  float x = 7, y = 7, z = 7, value = 7;
  for (const auto& uuid : { boxUUID, bareUUID, uuidOf(m_cylinderObject) })
  {
    EXPECT_FALSE(m_bindings.getCapsuleOffset(uuid.c_str(), &x, &y, &z));
    EXPECT_FALSE(m_bindings.setCapsuleOffset(uuid.c_str(), 1.0f, 1.0f, 1.0f));
    EXPECT_FALSE(m_bindings.getCapsuleRadius(uuid.c_str(), &value));
    EXPECT_FALSE(m_bindings.setCapsuleRadius(uuid.c_str(), 9.0f));
    EXPECT_FALSE(m_bindings.getCapsuleHeight(uuid.c_str(), &value));
    EXPECT_FALSE(m_bindings.setCapsuleHeight(uuid.c_str(), 9.0f));
  }

  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(7.0f));
  EXPECT_EQ(value, 7.0f);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // Positive control: the same accessors succeed on the capsule, and the box-only ones fail on it.
  const auto capsuleUUID = uuidOf(m_capsuleObject);
  EXPECT_TRUE(m_bindings.getCapsuleRadius(capsuleUUID.c_str(), &value));
  EXPECT_FALSE(m_bindings.getBoxSize(capsuleUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.getSphereRadius(capsuleUUID.c_str(), &value));
}

TEST_F(ColliderBindingsTest, ACapsuleSetRecordsAnEditOnlyWhenTheValueChanged)
{
  const auto capsuleUUID = uuidOf(m_capsuleObject);
  const auto nan = std::numeric_limits<float>::quiet_NaN();

  EXPECT_TRUE(m_bindings.setCapsuleRadius(capsuleUUID.c_str(), nan));
  EXPECT_TRUE(m_bindings.setCapsuleHeight(capsuleUUID.c_str(), 2.0f));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  EXPECT_TRUE(m_bindings.setCapsuleHeight(capsuleUUID.c_str(), 4.0f));

  const auto edits = BindingContext::takeComponentEdits();
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, m_capsuleObject->getUUID());
  EXPECT_EQ(edits[0].second, m_capsule);
}

TEST_F(ColliderBindingsTest, CylinderAccessorsRoundTripAndIgnoreInvalidInput)
{
  const auto cylinderUUID = uuidOf(m_cylinderObject);

  float x = 7, y = 7, z = 7, radius = 7, height = 7;
  ASSERT_TRUE(m_bindings.getCylinderOffset(cylinderUUID.c_str(), &x, &y, &z));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(0.0f));
  ASSERT_TRUE(m_bindings.getCylinderRadius(cylinderUUID.c_str(), &radius));
  EXPECT_EQ(radius, 0.5f);
  ASSERT_TRUE(m_bindings.getCylinderHeight(cylinderUUID.c_str(), &height));
  EXPECT_EQ(height, 2.0f);

  EXPECT_TRUE(m_bindings.setCylinderOffset(cylinderUUID.c_str(), 1.0f, 2.0f, 3.0f));
  EXPECT_TRUE(m_bindings.setCylinderRadius(cylinderUUID.c_str(), 0.75f));
  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), 3.0f));
  EXPECT_EQ(m_cylinder->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(m_cylinder->getLocalRadius(), 0.75f);
  EXPECT_EQ(m_cylinder->getLocalHeight(), 3.0f);

  ASSERT_TRUE(m_bindings.getCylinderOffset(cylinderUUID.c_str(), &x, &y, &z));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(1.0f, 2.0f, 3.0f));
  ASSERT_TRUE(m_bindings.getCylinderRadius(cylinderUUID.c_str(), &radius));
  EXPECT_EQ(radius, 0.75f);
  ASSERT_TRUE(m_bindings.getCylinderHeight(cylinderUUID.c_str(), &height));
  EXPECT_EQ(height, 3.0f);

  const auto nan = std::numeric_limits<float>::quiet_NaN();
  const auto inf = std::numeric_limits<float>::infinity();
  EXPECT_TRUE(m_bindings.setCylinderOffset(cylinderUUID.c_str(), nan, 0.0f, 0.0f));
  EXPECT_TRUE(m_bindings.setCylinderOffset(cylinderUUID.c_str(), 0.0f, inf, 0.0f));
  EXPECT_TRUE(m_bindings.setCylinderRadius(cylinderUUID.c_str(), nan));
  EXPECT_TRUE(m_bindings.setCylinderRadius(cylinderUUID.c_str(), inf));
  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), nan));
  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), -inf));
  EXPECT_EQ(m_cylinder->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(m_cylinder->getLocalRadius(), 0.75f);
  EXPECT_EQ(m_cylinder->getLocalHeight(), 3.0f);

  // The component clamps a negative radius or height to zero rather than refusing it.
  EXPECT_TRUE(m_bindings.setCylinderRadius(cylinderUUID.c_str(), -1.0f));
  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), -1.0f));
  EXPECT_EQ(m_cylinder->getLocalRadius(), 0.0f);
  EXPECT_EQ(m_cylinder->getLocalHeight(), 0.0f);
}

TEST_F(ColliderBindingsTest, CylinderAccessorsFailSafelyOnOtherShapesAndTheOtherWayRound)
{
  const auto cylinderUUID = uuidOf(m_cylinderObject);
  const auto unknown = uuids::to_string(objectManagerFixtures::unknownUUID());

  float x = 7, y = 7, z = 7, value = 7;
  for (const auto& uuid : { uuidOf(m_boxObject), uuidOf(m_sphereObject), uuidOf(m_capsuleObject),
                            uuidOf(m_bareObject), unknown })
  {
    EXPECT_FALSE(m_bindings.getCylinderOffset(uuid.c_str(), &x, &y, &z));
    EXPECT_FALSE(m_bindings.setCylinderOffset(uuid.c_str(), 1.0f, 1.0f, 1.0f));
    EXPECT_FALSE(m_bindings.getCylinderRadius(uuid.c_str(), &value));
    EXPECT_FALSE(m_bindings.setCylinderRadius(uuid.c_str(), 9.0f));
    EXPECT_FALSE(m_bindings.getCylinderHeight(uuid.c_str(), &value));
    EXPECT_FALSE(m_bindings.setCylinderHeight(uuid.c_str(), 9.0f));
  }
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(7.0f));
  EXPECT_EQ(value, 7.0f);
  EXPECT_EQ(m_capsule->getLocalRadius(), 0.5f);
  EXPECT_EQ(m_capsule->getLocalHeight(), 2.0f);
  EXPECT_EQ(m_capsule->getLocalPosition(), glm::vec3(0.0f));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // The other shapes' accessors refuse the cylinder, with its state untouched.
  EXPECT_FALSE(m_bindings.getBoxOffset(cylinderUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.setBoxSize(cylinderUUID.c_str(), 5.0f, 5.0f, 5.0f));
  EXPECT_FALSE(m_bindings.getSphereRadius(cylinderUUID.c_str(), &value));
  EXPECT_FALSE(m_bindings.setSphereRadius(cylinderUUID.c_str(), 5.0f));
  EXPECT_FALSE(m_bindings.getCapsuleOffset(cylinderUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.setCapsuleOffset(cylinderUUID.c_str(), 5.0f, 5.0f, 5.0f));
  EXPECT_FALSE(m_bindings.getCapsuleRadius(cylinderUUID.c_str(), &value));
  EXPECT_FALSE(m_bindings.setCapsuleRadius(cylinderUUID.c_str(), 5.0f));
  EXPECT_FALSE(m_bindings.getCapsuleHeight(cylinderUUID.c_str(), &value));
  EXPECT_FALSE(m_bindings.setCapsuleHeight(cylinderUUID.c_str(), 5.0f));
  EXPECT_FALSE(m_bindings.getConvexMeshOffset(cylinderUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.setConvexMeshOffset(cylinderUUID.c_str(), 5.0f, 5.0f, 5.0f));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(7.0f));
  EXPECT_EQ(value, 7.0f);
  EXPECT_EQ(m_cylinder->getLocalPosition(), glm::vec3(0.0f));
  EXPECT_EQ(m_cylinder->getLocalRadius(), 0.5f);
  EXPECT_EQ(m_cylinder->getLocalHeight(), 2.0f);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // Positive control: the cylinder accessors succeed on the cylinder.
  EXPECT_TRUE(m_bindings.getCylinderRadius(cylinderUUID.c_str(), &value));
  EXPECT_EQ(value, 0.5f);
}

TEST_F(ColliderBindingsTest, ACylinderSetRecordsAnEditOnlyWhenTheValueChanged)
{
  const auto cylinderUUID = uuidOf(m_cylinderObject);
  const auto nan = std::numeric_limits<float>::quiet_NaN();

  EXPECT_TRUE(m_bindings.setCylinderRadius(cylinderUUID.c_str(), nan));
  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), nan));
  EXPECT_TRUE(m_bindings.setCylinderOffset(cylinderUUID.c_str(), nan, 0.0f, 0.0f));
  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), 2.0f));
  EXPECT_TRUE(m_bindings.setCylinderRadius(cylinderUUID.c_str(), 0.5f));
  EXPECT_TRUE(m_bindings.setCylinderOffset(cylinderUUID.c_str(), 0.0f, 0.0f, 0.0f));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  EXPECT_TRUE(m_bindings.setCylinderHeight(cylinderUUID.c_str(), 4.0f));

  const auto edits = BindingContext::takeComponentEdits();
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, m_cylinderObject->getUUID());
  EXPECT_EQ(edits[0].second, m_cylinder);
}

TEST_F(ColliderBindingsTest, GetShapeNamesAConvexMeshAndItsAccessorsReadAndWriteTheOffset)
{
  const auto hullObject = fixtures::addObject(m_scene, "Hull");
  const auto hull = std::make_shared<ConvexMeshCollider>();
  hullObject->addComponent(hull);
  const auto hullUUID = uuidOf(hullObject);

  EXPECT_EQ(m_bindings.getShape(hullUUID.c_str()), 4);
  EXPECT_TRUE(m_bindings.has(hullUUID.c_str()));

  float x = -1, y = -1, z = -1;
  ASSERT_TRUE(m_bindings.getConvexMeshOffset(hullUUID.c_str(), &x, &y, &z));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(0.0f));

  EXPECT_TRUE(m_bindings.setConvexMeshOffset(hullUUID.c_str(), 1.0f, 2.0f, 3.0f));
  ASSERT_TRUE(m_bindings.getConvexMeshOffset(hullUUID.c_str(), &x, &y, &z));
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(hull->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));

  const auto edits = BindingContext::takeComponentEdits();
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, hullObject->getUUID());
  EXPECT_EQ(edits[0].second, hull);

  // A non-finite offset is accepted but changes nothing, so it records nothing.
  const auto nan = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(m_bindings.setConvexMeshOffset(hullUUID.c_str(), nan, 0.0f, 0.0f));
  EXPECT_EQ(hull->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ColliderBindingsTest, AConvexMeshReportsItsVertexCountAndTheCountFollowsTheHull)
{
  const auto hullObject = fixtures::addObject(m_scene, "Hull");
  const auto hull = std::make_shared<ConvexMeshCollider>();
  hullObject->addComponent(hull);
  const auto hullUUID = uuidOf(hullObject);

  uint32_t count = 0;
  ASSERT_TRUE(m_bindings.getConvexMeshVertexCount(hullUUID.c_str(), &count));
  EXPECT_EQ(count, 8u);

  const std::vector<glm::vec3> points{ { 0, 0, 0 }, { 2, 0, 0 }, { 0, 2, 0 }, { 0, 0, 2 } };
  const auto tetrahedron = buildConvexHull(points);
  ASSERT_TRUE(tetrahedron.has_value());
  ASSERT_TRUE(hull->setHull(*tetrahedron));

  ASSERT_TRUE(m_bindings.getConvexMeshVertexCount(hullUUID.c_str(), &count));
  EXPECT_EQ(count, 4u);
}

TEST_F(ColliderBindingsTest, ConvexMeshAccessorsFailSafelyOnOtherShapesAndTheOtherWayRound)
{
  const auto hullObject = fixtures::addObject(m_scene, "Hull");
  hullObject->addComponent(std::make_shared<ConvexMeshCollider>());
  const auto hullUUID = uuidOf(hullObject);

  float x = -7, y = -7, z = -7;
  uint32_t count = 99;
  for (const auto& uuid : { uuidOf(m_boxObject), uuidOf(m_capsuleObject), uuidOf(m_bareObject) })
  {
    EXPECT_FALSE(m_bindings.getConvexMeshOffset(uuid.c_str(), &x, &y, &z));
    EXPECT_FALSE(m_bindings.setConvexMeshOffset(uuid.c_str(), 1.0f, 1.0f, 1.0f));
    EXPECT_FALSE(m_bindings.getConvexMeshVertexCount(uuid.c_str(), &count));
  }
  EXPECT_EQ(glm::vec3(x, y, z), glm::vec3(-7.0f));
  EXPECT_EQ(count, 99u);
  EXPECT_EQ(m_box->getLocalPosition(), glm::vec3(0));
  EXPECT_EQ(m_capsule->getLocalPosition(), glm::vec3(0));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // The other shapes' accessors refuse a convex mesh, with its state untouched.
  float value = -7;
  EXPECT_FALSE(m_bindings.getBoxOffset(hullUUID.c_str(), &x, &y, &z));
  EXPECT_FALSE(m_bindings.setBoxSize(hullUUID.c_str(), 5.0f, 5.0f, 5.0f));
  EXPECT_FALSE(m_bindings.getSphereRadius(hullUUID.c_str(), &value));
  EXPECT_FALSE(m_bindings.getCapsuleRadius(hullUUID.c_str(), &value));
  EXPECT_FALSE(m_bindings.setCapsuleOffset(hullUUID.c_str(), 5.0f, 5.0f, 5.0f));
  EXPECT_EQ(value, -7.0f);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // Positive control: the convex accessors work on the hull.
  EXPECT_TRUE(m_bindings.getConvexMeshOffset(hullUUID.c_str(), &x, &y, &z));
  EXPECT_TRUE(m_bindings.getConvexMeshVertexCount(hullUUID.c_str(), &count));
}

TEST_F(ColliderBindingsTest, AScriptAssignsAndClearsARegisteredPhysicsMaterial)
{
  const auto boxUUID = uuidOf(m_boxObject);
  const std::string materialText = "66666666-6666-6666-6666-666666666666";
  const auto material = uuids::uuid::from_string(materialText).value();

  AssetRegistry assets;
  assets.registerAsset({ .uuid = material, .type = AssetType::PhysicsMaterial, .path = "Ice",
                         .body = PhysicsMaterial{}.serialize().dump() });

  EXPECT_FALSE(m_bindings.setMaterial(boxUUID.c_str(), materialText.c_str()));

  BindingContext::setAssetRegistry(&assets);

  EXPECT_STREQ(m_bindings.getMaterial(boxUUID.c_str()), "");
  EXPECT_TRUE(m_bindings.setMaterial(boxUUID.c_str(), materialText.c_str()));
  EXPECT_EQ(m_box->getMaterial(), material);
  EXPECT_EQ(m_bindings.getMaterial(boxUUID.c_str()), materialText);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_TRUE(m_bindings.setMaterial(boxUUID.c_str(), materialText.c_str()));
  EXPECT_FALSE(m_bindings.setMaterial(boxUUID.c_str(), "not a uuid"));
  EXPECT_FALSE(m_bindings.setMaterial(boxUUID.c_str(), "77777777-7777-7777-7777-777777777777"));
  EXPECT_FALSE(m_bindings.setMaterial(uuidOf(m_bareObject).c_str(), materialText.c_str()));
  EXPECT_EQ(m_box->getMaterial(), material);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  EXPECT_TRUE(m_bindings.setMaterial(boxUUID.c_str(), ""));
  EXPECT_TRUE(m_box->getMaterial().is_nil());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  BindingContext::setAssetRegistry(nullptr);
}

TEST_F(ColliderBindingsTest, ATerrainColliderAndAnAssetOfAnotherTypeAreRefusedAsMaterials)
{
  const std::string materialText = "66666666-6666-6666-6666-666666666666";
  const std::string modelText = "88888888-8888-8888-8888-888888888888";
  AssetRegistry assets;
  assets.registerAsset({ .uuid = uuids::uuid::from_string(materialText).value(), .type = AssetType::PhysicsMaterial,
                         .path = "Ice", .body = PhysicsMaterial{}.serialize().dump() });
  assets.registerAsset({ .uuid = uuids::uuid::from_string(modelText).value(), .type = AssetType::Model,
                         .path = "assets/models/a.glb" });
  BindingContext::setAssetRegistry(&assets);

  const auto terrainObject = fixtures::addObject(m_scene, "Terrain");
  const auto terrain = std::make_shared<Terrain>();
  terrainObject->addComponent(terrain);
  const auto boxUUID = uuidOf(m_boxObject);

  EXPECT_FALSE(m_bindings.setMaterial(uuidOf(terrainObject).c_str(), materialText.c_str()));
  EXPECT_TRUE(terrain->getMaterial().is_nil());
  EXPECT_FALSE(m_bindings.setMaterial(boxUUID.c_str(), modelText.c_str()));
  EXPECT_TRUE(m_box->getMaterial().is_nil());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // The registry and the material are good: the same call succeeds on a box.
  EXPECT_TRUE(m_bindings.setMaterial(boxUUID.c_str(), materialText.c_str()));

  BindingContext::setAssetRegistry(nullptr);
}
