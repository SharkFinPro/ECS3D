#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "TestScene.h"

#include "BindingContext.h"
#include "PhysicsSystem.h"
#include "RigidBodyBindings.h"
#include "TransformBindings.h"

#include "WorldUnits.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using objectManagerFixtures::unknownUUID;

  constexpr float inf = std::numeric_limits<float>::infinity();

  class TransformRigidBodyBindingsTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      scene = fixtures::makeScene();
      BindingContext::setObjectManager(scene.objectManager.get());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::setStepSeconds(BindingContext::defaultStepSeconds);
      BindingContext::setAssetRegistry(nullptr);
      BindingContext::setRaycast(nullptr);
      BindingContext::setOverlapSphere(nullptr);
      static_cast<void>(BindingContext::takeSpawned());
      static_cast<void>(BindingContext::takeDestroyed());
      static_cast<void>(BindingContext::takeComponentEdits());
      static_cast<void>(BindingContext::takeStructuralComponentChanges());
    }

    fixtures::Scene scene;
    TransformBindings transform = TransformBindingsProvider::getBindings();
    RigidBodyBindings rigidBody = RigidBodyBindingsProvider::getBindings();
  };

  std::string uuidOf(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  uint64_t handleOf(const std::string& uuid)
  {
    return TransformBindingsProvider::getBindings().acquireHandle(uuid.c_str());
  }

  glm::vec3 readVec3(TransformAccess (*getter)(uint64_t, glm::vec3*), const std::string& uuid)
  {
    glm::vec3 value(0.0f);
    getter(handleOf(uuid), &value);
    return value;
  }

  glm::vec3 readVec3(void (*getter)(const char*, float*, float*, float*), const std::string& uuid)
  {
    float x = 0, y = 0, z = 0;
    getter(uuid.c_str(), &x, &y, &z);
    return { x, y, z };
  }

  // --- Transform -------------------------------------------------------------------------------------

  TEST_F(TransformRigidBodyBindingsTest, TransformWorldGettersCombineWithTheParent)
  {
    const auto parent = fixtures::addObject(scene, "parent", glm::vec3(10, 0, 0), glm::vec3(2, 2, 2));
    const auto child = fixtures::addChildObject(scene, "child", parent);
    fixtures::transformOf(child)->setScale(glm::vec3(3, 3, 3));
    fixtures::transformOf(child)->setRotation(glm::vec3(0, 30, 0));
    const auto uuid = uuidOf(child);

    fixtures::expectNear("world scale", readVec3(transform.getScale, uuid), glm::vec3(6, 6, 6), 1e-4f);
    fixtures::expectNear("world rotation", readVec3(transform.getRotation, uuid), glm::vec3(0, 30, 0), 1e-3f);

    // The local getter of the same object differs, so the world one really did combine.
    fixtures::expectNear("local scale", readVec3(transform.getLocalScale, uuid), glm::vec3(3, 3, 3));
  }

  // A grandchild of two rotated, scaled and offset parents.
  std::shared_ptr<Object> addNestedChild(const fixtures::Scene& scene)
  {
    const auto root = fixtures::addObject(scene, "root", glm::vec3(10, -3, 7), glm::vec3(2, 3, 0.5f));
    fixtures::transformOf(root)->setRotation(glm::vec3(20, 135, -40));
    const auto middle = fixtures::addChildObject(scene, "middle", root);
    fixtures::transformOf(middle)->setPosition(glm::vec3(1, 2, 3));
    fixtures::transformOf(middle)->setRotation(glm::vec3(-15, 80, 10));
    fixtures::transformOf(middle)->setScale(glm::vec3(0.5f, 1.5f, 4));
    const auto child = fixtures::addChildObject(scene, "child", middle);
    fixtures::transformOf(child)->setPosition(glm::vec3(0.3f, -0.7f, 1.1f));
    fixtures::transformOf(child)->setRotation(glm::vec3(5, -100, 33));
    fixtures::transformOf(child)->setScale(glm::vec3(1.3f, 0.7f, 2.1f));
    return child;
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformWorldSettersConvertThroughTheParents)
  {
    const auto uuid = uuidOf(addNestedChild(scene));

    transform.setWorldPosition(handleOf(uuid), 4.0f, 5.0f, -6.0f);
    transform.setWorldRotation(handleOf(uuid), 10.0f, 20.0f, 30.0f);
    transform.setWorldScale(handleOf(uuid), 2.0f, 3.0f, 4.0f);

    fixtures::expectNear("position", readVec3(transform.getPosition, uuid), glm::vec3(4, 5, -6), 1e-3f);
    fixtures::expectNear("rotation", readVec3(transform.getRotation, uuid), glm::vec3(10, 20, 30), 1e-3f);
    fixtures::expectNear("scale", readVec3(transform.getScale, uuid), glm::vec3(2, 3, 4), 1e-4f);
    EXPECT_GT(glm::length(readVec3(transform.getLocalPosition, uuid) - glm::vec3(4, 5, -6)), 1.0f);
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformWritingBackAWorldReadMovesNothing)
  {
    const auto child = addNestedChild(scene);
    const auto uuid = uuidOf(child);
    const auto handle = handleOf(uuid);
    const auto position = readVec3(transform.getLocalPosition, uuid);
    const auto rotation = readVec3(transform.getLocalRotation, uuid);
    const auto scale = readVec3(transform.getLocalScale, uuid);
    const auto stamp = fixtures::transformOf(child)->getLocalUpdateID();

    for (int i = 0; i < 100; ++i)
    {
      const auto worldPosition = readVec3(transform.getPosition, uuid);
      const auto worldRotation = readVec3(transform.getRotation, uuid);
      const auto worldScale = readVec3(transform.getScale, uuid);
      transform.setWorldPosition(handle, worldPosition.x, worldPosition.y, worldPosition.z);
      transform.setWorldRotation(handle, worldRotation.x, worldRotation.y, worldRotation.z);
      transform.setWorldScale(handle, worldScale.x, worldScale.y, worldScale.z);
    }

    EXPECT_EQ(readVec3(transform.getLocalPosition, uuid), position);
    EXPECT_EQ(readVec3(transform.getLocalRotation, uuid), rotation);
    EXPECT_EQ(readVec3(transform.getLocalScale, uuid), scale);
    EXPECT_EQ(fixtures::transformOf(child)->getLocalUpdateID(), stamp);

    transform.setWorldPosition(handle, 0.0f, 0.0f, 0.0f);
    EXPECT_GT(fixtures::transformOf(child)->getLocalUpdateID(), stamp);
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformWorldSettersOnARootSetItsOwnValues)
  {
    const auto uuid = uuidOf(fixtures::addObject(scene, "object"));

    transform.setWorldPosition(handleOf(uuid), 1.0f, 2.0f, 3.0f);
    transform.setWorldRotation(handleOf(uuid), 10.0f, 200.0f, 30.0f);
    transform.setWorldScale(handleOf(uuid), 4.0f, 5.0f, 6.0f);

    EXPECT_EQ(readVec3(transform.getLocalPosition, uuid), glm::vec3(1, 2, 3));
    EXPECT_EQ(readVec3(transform.getLocalRotation, uuid), glm::vec3(10, 200, 30));
    EXPECT_EQ(readVec3(transform.getLocalScale, uuid), glm::vec3(4, 5, 6));
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformWorldSettersKeepTheAxisAParentFlattens)
  {
    const auto parent = fixtures::addObject(scene, "parent", glm::vec3(0), glm::vec3(2, 0, 2));
    const auto child = fixtures::addChildObject(scene, "child", parent);
    fixtures::transformOf(child)->setPosition(glm::vec3(1, 7, 1));
    fixtures::transformOf(child)->setScale(glm::vec3(1, 7, 1));
    const auto uuid = uuidOf(child);

    transform.setWorldPosition(handleOf(uuid), 4.0f, 5.0f, 6.0f);
    transform.setWorldScale(handleOf(uuid), 4.0f, 5.0f, 6.0f);

    fixtures::expectNear("position", readVec3(transform.getLocalPosition, uuid), glm::vec3(2, 7, 3), 1e-4f);
    fixtures::expectNear("scale", readVec3(transform.getLocalScale, uuid), glm::vec3(2, 7, 3), 1e-4f);
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformWorldSettersRefuseANonFiniteValueOnAChild)
  {
    const auto uuid = uuidOf(addNestedChild(scene));
    const auto position = readVec3(transform.getLocalPosition, uuid);
    const auto scale = readVec3(transform.getLocalScale, uuid);
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();

    transform.setWorldPosition(handleOf(uuid), nan, 5.0f, 5.0f);
    transform.setWorldScale(handleOf(uuid), nan, 5.0f, 5.0f);
    EXPECT_EQ(readVec3(transform.getLocalPosition, uuid), position);
    EXPECT_EQ(readVec3(transform.getLocalScale, uuid), scale);

    transform.setWorldScale(handleOf(uuid), 5.0f, 5.0f, 5.0f);
    EXPECT_NE(readVec3(transform.getLocalScale, uuid), scale);
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformWorldBatchPlacesAChildListedAfterItsParent)
  {
    const auto parent = fixtures::addObject(scene, "parent", glm::vec3(1, 0, 0), glm::vec3(2));
    const auto child = fixtures::addChildObject(scene, "child", parent);
    std::vector<uint64_t> handles = { handleOf(uuidOf(parent)), handleOf(uuidOf(child)), 0 };
    const std::vector<glm::vec3> positions = { { 10, 0, 0 }, { 12, 4, 0 }, { 1, 1, 1 } };

    EXPECT_EQ(transform.setWorldPositions(handles.data(), 3, positions.data()), 2);

    fixtures::expectNear("parent", readVec3(transform.getPosition, uuidOf(parent)), positions[0], 1e-4f);
    fixtures::expectNear("child", readVec3(transform.getPosition, uuidOf(child)), positions[1], 1e-4f);
    EXPECT_EQ(handles[2], 0u);
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformSetScaleAndRotationWriteTheLocalValues)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto uuid = uuidOf(object);

    transform.setScale(handleOf(uuid), 2.0f, 3.0f, 4.0f);
    transform.setRotation(handleOf(uuid), 10.0f, 20.0f, 30.0f);
    fixtures::expectNear("scale", readVec3(transform.getLocalScale, uuid), glm::vec3(2, 3, 4));
    fixtures::expectNear("rotation", readVec3(transform.getLocalRotation, uuid), glm::vec3(10, 20, 30));

    transform.setScale(handleOf(uuid), inf, 1.0f, 1.0f);
    transform.setRotation(handleOf(uuid), 0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f);
    fixtures::expectNear("scale kept", readVec3(transform.getLocalScale, uuid), glm::vec3(2, 3, 4));
    fixtures::expectNear("rotation kept", readVec3(transform.getLocalRotation, uuid), glm::vec3(10, 20, 30));

    // Transform rides the state delta, so none of these buffer a component edit.
    EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformMoveAddsToThePositionAndIgnoresNonFiniteSteps)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto uuid = uuidOf(object);

    transform.move(handleOf(uuid), 1.0f, 1.0f, 1.0f);
    fixtures::expectNear(fixtures::positionOf(object), glm::vec3(2, 3, 4));

    transform.move(handleOf(uuid), inf, 0.0f, 0.0f);
    fixtures::expectNear(fixtures::positionOf(object), glm::vec3(2, 3, 4));
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformStartAndStopSwapBetweenLiveAndAuthoredValues)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto uuid = uuidOf(object);

    transform.start(handleOf(uuid));
    transform.move(handleOf(uuid), 5.0f, 0.0f, 0.0f);
    fixtures::expectNear("live", fixtures::positionOf(object), glm::vec3(6, 2, 3));

    transform.stop(handleOf(uuid));
    fixtures::expectNear("authored", fixtures::positionOf(object), glm::vec3(1, 2, 3));
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformHasAndUnknownTargetsChangeNothing)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto uuid = uuidOf(object);
    const auto unknown = uuids::to_string(unknownUUID());

    EXPECT_TRUE(transform.has(uuid.c_str()));
    EXPECT_FALSE(transform.has(unknown.c_str()));
    EXPECT_FALSE(transform.has("not-a-uuid"));
    EXPECT_FALSE(transform.has(nullptr));

    transform.setScale(handleOf(unknown), 9, 9, 9);
    transform.setRotation(handleOf(unknown), 9, 9, 9);
    transform.move(handleOf(unknown), 9, 9, 9);
    transform.start(handleOf(unknown));
    transform.stop(handleOf(unknown));
    transform.setScale(0, 9, 9, 9);
    fixtures::expectNear(fixtures::positionOf(object), glm::vec3(1, 2, 3));
    fixtures::expectNear("scale", readVec3(transform.getLocalScale, uuid), glm::vec3(1, 1, 1));

    glm::vec3 value(5.0f, 6.0f, 7.0f);
    transform.getScale(handleOf(unknown), &value);
    transform.getRotation(handleOf(unknown), &value);
    transform.getPosition(handleOf(unknown), &value);
    fixtures::expectNear(value, glm::vec3(5, 6, 7));

    // Positive control: the live uuid is acted on.
    transform.setScale(handleOf(uuid), 9, 9, 9);
    fixtures::expectNear("scale", readVec3(transform.getLocalScale, uuid), glm::vec3(9, 9, 9));
  }

  // The rotation of the matrix the renderer builds for one level, without its scale or translation.
  glm::mat4 eulerMatrix(const glm::vec3& degrees)
  {
    const glm::vec3 radians = glm::radians(degrees);
    return glm::rotate(glm::mat4(1.0f), radians.z, { 0, 0, 1 })
      * glm::rotate(glm::mat4(1.0f), radians.y, { 0, 1, 0 })
      * glm::rotate(glm::mat4(1.0f), radians.x, { 1, 0, 0 });
  }

  glm::quat readOrientation(const TransformBindings& bindings, const std::string& uuid)
  {
    float xyzw[4] = {};
    bindings.getOrientation(bindings.acquireHandle(uuid.c_str()), xyzw);
    return glm::quat(xyzw[3], xyzw[0], xyzw[1], xyzw[2]);
  }

  void expectAxes(const glm::quat& orientation, const glm::mat4& world)
  {
    fixtures::expectNear("right", orientation * glm::vec3(1, 0, 0), glm::vec3(world[0]), 1e-4f);
    fixtures::expectNear("up", orientation * glm::vec3(0, 1, 0), glm::vec3(world[1]), 1e-4f);
    fixtures::expectNear("forward", orientation * glm::vec3(0, 0, -1), -glm::vec3(world[2]), 1e-4f);
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformOrientationMatchesTheWorldMatrixThroughAFullTurn)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto uuid = uuidOf(object);

    for (int step = 0; step <= 48; ++step)
    {
      const glm::vec3 rotation(10.0f, static_cast<float>(step) * 7.5f, 5.0f);
      SCOPED_TRACE(rotation.y);
      fixtures::transformOf(object)->setRotation(rotation);
      expectAxes(readOrientation(transform, uuid), eulerMatrix(rotation));
    }
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformOrientationComposesRotatedParentsAndIgnoresScale)
  {
    const auto parent = fixtures::addObject(scene, "parent");
    const auto child = fixtures::addChildObject(scene, "child", parent);
    const auto uuid = uuidOf(child);
    fixtures::transformOf(parent)->setScale({ -2.0f, 1.0f, 3.0f });
    fixtures::transformOf(child)->setScale({ 1.0f, -4.0f, 0.5f });

    for (const auto& parentRotation : { glm::vec3(120, 0, 0), glm::vec3(0, 135, 0), glm::vec3(0, 0, 100) })
    {
      fixtures::transformOf(parent)->setRotation(parentRotation);

      for (int step = 0; step <= 48; ++step)
      {
        const glm::vec3 rotation(0.0f, static_cast<float>(step) * 7.5f, 0.0f);
        SCOPED_TRACE(rotation.y);
        fixtures::transformOf(child)->setRotation(rotation);
        expectAxes(readOrientation(transform, uuid), eulerMatrix(parentRotation) * eulerMatrix(rotation));
      }
    }
  }

  TEST_F(TransformRigidBodyBindingsTest, TransformOrientationMissLeavesTheCallerBufferAlone)
  {
    const auto unknown = uuids::to_string(unknownUUID());

    float xyzw[4] = { 5, 6, 7, 8 };
    transform.getOrientation(handleOf(unknown), xyzw);
    transform.getOrientation(0, xyzw);
    fixtures::expectNear(glm::vec3(xyzw[0], xyzw[1], xyzw[2]), glm::vec3(5, 6, 7));
    EXPECT_FLOAT_EQ(xyzw[3], 8.0f);

    const auto object = fixtures::addObject(scene, "object");
    transform.getOrientation(handleOf(uuidOf(object)), xyzw);
    fixtures::expectNear(glm::vec3(xyzw[0], xyzw[1], xyzw[2]), glm::vec3(0));
    EXPECT_FLOAT_EQ(xyzw[3], 1.0f);
  }

  // --- RigidBody -------------------------------------------------------------------------------------

  TEST_F(TransformRigidBodyBindingsTest, RigidBodySetVelocitiesWriteTheComponentAndIgnoreNonFinite)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto body = fixtures::addRigidBody(object);
    const auto uuid = uuidOf(object);

    const float perMeterSecond = worldUnitsPerMeter * BindingContext::defaultStepSeconds;
    rigidBody.setVelocity(uuid.c_str(), 1.0f, 2.0f, 3.0f);
    rigidBody.setAngularVelocity(uuid.c_str(), 4.0f, 5.0f, 6.0f);
    fixtures::expectNear("velocity", body->getVelocity(), glm::vec3(1, 2, 3) * perMeterSecond);
    fixtures::expectNear("angular velocity", body->getAngularVelocity(), glm::vec3(4, 5, 6));

    rigidBody.setVelocity(uuid.c_str(), inf, 0.0f, 0.0f);
    rigidBody.setAngularVelocity(uuid.c_str(), 0.0f, inf, 0.0f);
    fixtures::expectNear("velocity kept", body->getVelocity(), glm::vec3(1, 2, 3) * perMeterSecond);
    fixtures::expectNear("angular velocity kept", body->getAngularVelocity(), glm::vec3(4, 5, 6));

    EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
  }

  TEST_F(TransformRigidBodyBindingsTest, RigidBodyVelocityIsMetersPerSecondAtTheTickStep)
  {
    EXPECT_FLOAT_EQ(BindingContext::defaultStepSeconds, PhysicsSystem::referenceStep);

    const auto object = fixtures::addObject(scene, "object");
    const auto body = fixtures::addRigidBody(object);
    const auto uuid = uuidOf(object);

    for (const float step : { 0.1f, BindingContext::defaultStepSeconds })
    {
      BindingContext::setStepSeconds(step);
      rigidBody.setVelocity(uuid.c_str(), 2.0f, -1.0f, 0.5f);

      fixtures::expectNear("stored", body->getVelocity(),
                           glm::vec3(2.0f, -1.0f, 0.5f) * PhysicsSystem::unitsPerMeter * step);
      fixtures::expectNear("round trip", readVec3(rigidBody.getVelocity, uuid), glm::vec3(2.0f, -1.0f, 0.5f));
    }

    BindingContext::setStepSeconds(0.1f);
    BindingContext::setStepSeconds(0.0f);
    EXPECT_FLOAT_EQ(BindingContext::getStepSeconds(), 0.1f);
  }

  TEST_F(TransformRigidBodyBindingsTest, RigidBodyIsFallingAndHasReadTheLiveObject)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto body = fixtures::addRigidBody(object);
    const auto bare = fixtures::addObject(scene, "bare");
    const auto uuid = uuidOf(object);

    body->setFalling(false);
    EXPECT_FALSE(rigidBody.isFalling(uuid.c_str()));
    body->setFalling(true);
    EXPECT_TRUE(rigidBody.isFalling(uuid.c_str()));

    EXPECT_TRUE(rigidBody.has(uuid.c_str()));
    EXPECT_FALSE(rigidBody.has(uuidOf(bare).c_str()));
    EXPECT_FALSE(rigidBody.has(uuids::to_string(unknownUUID()).c_str()));
    EXPECT_FALSE(rigidBody.has("not-a-uuid"));
    EXPECT_FALSE(rigidBody.has(nullptr));
    EXPECT_FALSE(rigidBody.isFalling(uuidOf(bare).c_str()));
  }

  TEST_F(TransformRigidBodyBindingsTest, RigidBodyAngularVelocityMissLeavesTheCallerBufferAlone)
  {
    const auto unknown = uuids::to_string(unknownUUID());

    float x = 5, y = 6, z = 7;
    rigidBody.getAngularVelocity(unknown.c_str(), &x, &y, &z);
    fixtures::expectNear(glm::vec3(x, y, z), glm::vec3(5, 6, 7));

    const auto object = fixtures::addObject(scene, "object");
    fixtures::addRigidBody(object)->setAngularVelocity(glm::vec3(1, 2, 3));
    rigidBody.getAngularVelocity(uuidOf(object).c_str(), &x, &y, &z);
    fixtures::expectNear(glm::vec3(x, y, z), glm::vec3(1, 2, 3));
  }

  TEST_F(TransformRigidBodyBindingsTest, RigidBodyNonFiniteFrictionRecordsNoEditWithPositiveControl)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto body = fixtures::addRigidBody(object);
    const auto uuid = uuidOf(object);
    const auto defaultFriction = body->getFriction();

    rigidBody.setFriction(uuid.c_str(), inf);
    EXPECT_FLOAT_EQ(body->getFriction(), defaultFriction);
    EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

    rigidBody.setFriction(uuid.c_str(), defaultFriction + 0.25f);
    EXPECT_FLOAT_EQ(body->getFriction(), defaultFriction + 0.25f);
    const auto edits = BindingContext::takeComponentEdits();
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].second, body);
  }

  TEST_F(TransformRigidBodyBindingsTest, RigidBodySettersAndGettersOnAMissingBodyDoNothing)
  {
    const auto bare = fixtures::addObject(scene, "bare");
    const std::string ids[] = { uuids::to_string(unknownUUID()), uuidOf(bare), "not-a-uuid" };

    for (const auto& id : ids)
    {
      rigidBody.setGravity(id.c_str(), -2.0f);
      rigidBody.setDoGravity(id.c_str(), false);
      rigidBody.setFriction(id.c_str(), 0.5f);
      rigidBody.setVelocity(id.c_str(), 1, 1, 1);
      rigidBody.setAngularVelocity(id.c_str(), 1, 1, 1);
      rigidBody.applyForce(id.c_str(), 1, 1, 1, 0, 0, 0, static_cast<int>(ForceMode::impulse));
      EXPECT_FLOAT_EQ(rigidBody.getGravity(id.c_str()), 0.0f);
      EXPECT_FLOAT_EQ(rigidBody.getFriction(id.c_str()), 0.0f);
    }
    EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

    // Positive control: with a body present the same setter records an edit.
    const auto body = fixtures::addRigidBody(bare);
    rigidBody.setGravity(uuidOf(bare).c_str(), body->getGravity() - 2.0f);
    EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  }

  // --- BindingContext --------------------------------------------------------------------------------

  bool stubRaycast(ObjectManager&, const glm::vec3&, const glm::vec3&, float, uint32_t, const uuids::uuid&,
                   uuids::uuid&, glm::vec3&, glm::vec3&, float&, bool)
  {
    return false;
  }

  void stubOverlap(ObjectManager&, const glm::vec3&, float, uint32_t, const uuids::uuid&,
                   std::vector<uuids::uuid>&, bool)
  {}

  TEST_F(TransformRigidBodyBindingsTest, BindingContextPointersRoundTrip)
  {
    EXPECT_EQ(BindingContext::getObjectManager(), scene.objectManager.get());

    BindingContext::setAssetRegistry(nullptr);
    BindingContext::setRaycast(nullptr);
    BindingContext::setOverlapSphere(nullptr);

    AssetRegistry registry;
    EXPECT_EQ(BindingContext::getAssetRegistry(), nullptr);
    BindingContext::setAssetRegistry(&registry);
    EXPECT_EQ(BindingContext::getAssetRegistry(), &registry);
    BindingContext::setAssetRegistry(nullptr);
    EXPECT_EQ(BindingContext::getAssetRegistry(), nullptr);

    EXPECT_EQ(BindingContext::getRaycast(), nullptr);
    BindingContext::setRaycast(&stubRaycast);
    EXPECT_EQ(BindingContext::getRaycast(), &stubRaycast);

    EXPECT_EQ(BindingContext::getOverlapSphere(), nullptr);
    BindingContext::setOverlapSphere(&stubOverlap);
    EXPECT_EQ(BindingContext::getOverlapSphere(), &stubOverlap);
  }

  TEST_F(TransformRigidBodyBindingsTest, BindingContextSpawnAndDestroyDrainInOrderOnce)
  {
    const auto a = fixtures::addObject(scene, "a");
    const auto b = fixtures::addObject(scene, "b");

    BindingContext::recordSpawn(a);
    BindingContext::recordSpawn(b);
    BindingContext::recordDestroy(b->getUUID());
    BindingContext::recordDestroy(a->getUUID());

    const auto spawned = BindingContext::takeSpawned();
    ASSERT_EQ(spawned.size(), 2u);
    EXPECT_EQ(spawned[0], a);
    EXPECT_EQ(spawned[1], b);

    const auto destroyed = BindingContext::takeDestroyed();
    ASSERT_EQ(destroyed.size(), 2u);
    EXPECT_EQ(destroyed[0], b->getUUID());
    EXPECT_EQ(destroyed[1], a->getUUID());

    EXPECT_TRUE(BindingContext::takeSpawned().empty());
    EXPECT_TRUE(BindingContext::takeDestroyed().empty());
  }
}
