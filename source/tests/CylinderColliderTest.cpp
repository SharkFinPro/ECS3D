#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/CylinderCollider.h"

#include <Protocol.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
  using fixtures::expectNear;

  constexpr float tolerance = 1e-4f;

  // The Object is the collider's lifetime anchor: it holds the Transform the collider resolves through.
  std::pair<std::shared_ptr<Object>, std::shared_ptr<CylinderCollider>> makeCylinder(
    const glm::vec3& position = glm::vec3(0), const glm::vec3& scale = glm::vec3(1))
  {
    auto object = std::make_shared<Object>("Collider");
    const auto transform = object->getComponent<Transform>(ComponentType::transform);
    transform->setPosition(position);
    transform->setScale(scale);

    auto cylinder = std::make_shared<CylinderCollider>();
    object->addComponent(cylinder);

    return { object, cylinder };
  }

  std::shared_ptr<Transform> transformOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<Transform>(ComponentType::transform);
  }

  net::Message packed(const CylinderCollider& cylinder)
  {
    net::Message message(net::MessageType::undefined);
    cylinder.pack(message);

    return message;
  }

  // pack writes the type discriminator first; unpack expects the reader positioned after it.
  void unpackInto(CylinderCollider& cylinder, const net::Message& message)
  {
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    cylinder.unpack(reader);
  }

  void expectSameShape(CylinderCollider& actual, CylinderCollider& expected)
  {
    expectNear("position", actual.getLocalPosition(), expected.getLocalPosition());
    expectNear("rotation", actual.getLocalRotation(), expected.getLocalRotation());
    EXPECT_EQ(actual.getLocalRadius(), expected.getLocalRadius());
    EXPECT_EQ(actual.getLocalHeight(), expected.getLocalHeight());
    EXPECT_EQ(actual.getRenderCollider(), expected.getRenderCollider());
    EXPECT_EQ(actual.isTrigger(), expected.isTrigger());
    EXPECT_EQ(actual.getLayer(), expected.getLayer());
    EXPECT_EQ(actual.getMask(), expected.getMask());
  }

  std::shared_ptr<CylinderCollider> customized()
  {
    auto cylinder = std::make_shared<CylinderCollider>();
    cylinder->setPosition({ 1.0f, -2.0f, 3.0f });
    cylinder->setRotation({ 10.0f, 20.0f, 30.0f });
    cylinder->setRadius(0.75f);
    cylinder->setHeight(3.5f);
    cylinder->setRenderCollider(true);
    cylinder->setIsTrigger(false);
    cylinder->setLayer(5);
    cylinder->setMask(0xF0F0u);

    return cylinder;
  }

  // The exact half extent of a cylinder's bounding box along an axis whose direction cosine with the cylinder is a.
  float halfExtent(const float halfHeight, const float radius, const float a)
  {
    return halfHeight * std::abs(a) + radius * std::sqrt(1.0f - a * a);
  }
}

TEST(CylinderCollider, StartsUprightWithTheDocumentedDefaults)
{
  const auto [object, cylinder] = makeCylinder();

  EXPECT_EQ(cylinder->getColliderType(), ColliderType::cylinderCollider);
  EXPECT_EQ(cylinder->getSubType(), ComponentType::SubComponentType_cylinderCollider);
  EXPECT_EQ(cylinder->getLocalRadius(), 0.5f);
  EXPECT_EQ(cylinder->getLocalHeight(), 1.0f);
  EXPECT_EQ(cylinder->getLocalPosition(), glm::vec3(0));
  EXPECT_EQ(cylinder->getLocalRotation(), glm::vec3(0));
  EXPECT_EQ(componentTypeToString.at(ComponentType::SubComponentType_cylinderCollider), "Cylinder Collider");
}

TEST(CylinderCollider, TheRegistryCreatesOneByItsKey)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto component = registry.create("Cylinder");
  ASSERT_NE(component, nullptr);
  EXPECT_NE(std::dynamic_pointer_cast<CylinderCollider>(component), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::SubComponentType_cylinderCollider), "Cylinder");
  EXPECT_EQ(subComponentTypeToParent.at(ComponentType::SubComponentType_cylinderCollider), ComponentType::collider);

  // Positive control: another key does not make one.
  EXPECT_EQ(std::dynamic_pointer_cast<CylinderCollider>(registry.create("Capsule")), nullptr);
}

TEST(CylinderCollider, ItsWireDiscriminatorComesAfterEveryExistingType)
{
  // The packed value is the wire discriminator, so it may not move an existing type.
  EXPECT_GT(static_cast<uint8_t>(ComponentType::SubComponentType_cylinderCollider),
            static_cast<uint8_t>(ComponentType::hingeJoint));
  EXPECT_LT(static_cast<uint8_t>(ComponentType::SubComponentType_cylinderCollider),
            static_cast<uint8_t>(ComponentType::count));
}

TEST(CylinderCollider, ItsJsonSaysCylinderAndRoundTrips)
{
  const auto source = customized();
  const auto saved = source->serialize();

  EXPECT_EQ(saved.at("type"), "Collider");
  EXPECT_EQ(saved.at("subType"), "Cylinder");

  CylinderCollider loaded;
  loaded.loadFromJSON(saved);

  expectSameShape(loaded, *source);
  EXPECT_TRUE(loaded.getRenderCollider());
  EXPECT_FALSE(loaded.isTrigger());

  // Positive control: the default cylinder really differs from the one that was saved.
  CylinderCollider untouched;
  EXPECT_NE(untouched.getLocalRadius(), source->getLocalRadius());
  EXPECT_NE(untouched.getLocalHeight(), source->getLocalHeight());
}

TEST(CylinderCollider, ItRoundTripsThroughTheWire)
{
  const auto source = customized();
  const auto message = packed(*source);

  const auto bytes = message.bytes();
  ASSERT_GE(bytes.size(), sizeof(ComponentType));
  EXPECT_EQ(static_cast<uint8_t>(bytes[0]), static_cast<uint8_t>(ComponentType::SubComponentType_cylinderCollider));

  CylinderCollider loaded;
  unpackInto(loaded, message);

  expectSameShape(loaded, *source);
  EXPECT_TRUE(loaded.getRenderCollider());
  EXPECT_FALSE(loaded.isTrigger());

  CylinderCollider untouched;
  EXPECT_NE(untouched.getLocalRadius(), source->getLocalRadius());
}

TEST(CylinderCollider, AJsonBlobWithoutTheFlagsLoadsWithTheirDefaults)
{
  auto saved = customized()->serialize();
  saved.erase("renderCollider");
  saved.erase("isTrigger");
  saved.erase("layer");
  saved.erase("mask");

  CylinderCollider loaded;
  loaded.loadFromJSON(saved);

  EXPECT_FALSE(loaded.getRenderCollider());
  EXPECT_FALSE(loaded.isTrigger());
  EXPECT_EQ(loaded.getLayer(), 0u);
  EXPECT_EQ(loaded.getMask(), 0xFFFFFFFFu);
  EXPECT_EQ(loaded.getLocalRadius(), 0.75f);
}

TEST(CylinderCollider, AJsonBlobWithoutAShapeFieldIsRefused)
{
  const auto saved = customized()->serialize();

  for (const char* key : { "position", "rotation", "radius", "height" })
  {
    auto damaged = saved;
    damaged.erase(key);

    CylinderCollider loaded;
    EXPECT_THROW(loaded.loadFromJSON(damaged), std::exception) << key;
  }

  CylinderCollider control;
  EXPECT_NO_THROW(control.loadFromJSON(saved));
}

TEST(CylinderCollider, EveryTruncatedWirePayloadIsRefused)
{
  const auto full = packed(*customized());
  const auto bytes = full.bytes();
  const std::size_t discriminator = sizeof(ComponentType);

  ASSERT_GT(bytes.size(), discriminator);

  for (std::size_t length = discriminator; length < bytes.size(); ++length)
  {
    net::Message prefix(net::MessageType::undefined);
    for (std::size_t i = 0; i < length; ++i)
    {
      prefix.write(static_cast<uint8_t>(bytes[i]));
    }

    CylinderCollider loaded;
    EXPECT_THROW(unpackInto(loaded, prefix), std::runtime_error) << "prefix of " << length << " bytes";
  }

  CylinderCollider loaded;
  EXPECT_NO_THROW(unpackInto(loaded, full));
}

TEST(CylinderCollider, AnObjectHoldingOneSavesAndLoadsItBack)
{
  const auto source = fixtures::makeScene();
  const auto drum = fixtures::addObject(source, "Drum");
  drum->addComponent(customized());

  const auto target = fixtures::makeScene();
  target.objectManager->restoreFromJSON(source.objectManager->serialize().at("objects"));

  ASSERT_EQ(target.objectManager->getAllObjects().size(), 1u);

  const auto loaded = target.objectManager->getAllObjects().front();
  const auto cylinder =
    std::dynamic_pointer_cast<CylinderCollider>(loaded->getComponent<Collider>(ComponentType::collider));
  ASSERT_NE(cylinder, nullptr);
  EXPECT_EQ(cylinder->getLocalRadius(), 0.75f);
  EXPECT_EQ(cylinder->getLocalHeight(), 3.5f);
  EXPECT_EQ(cylinder->getLayer(), 5u);
}

TEST(CylinderCollider, AnUprightCylinderSpansItsHeightAndDiameter)
{
  const auto [object, cylinder] = makeCylinder({ 1, 2, 3 });

  EXPECT_NEAR(cylinder->getRadius(), 0.5f, tolerance);
  EXPECT_NEAR(cylinder->getHalfHeight(), 0.5f, tolerance);
  expectNear("axis", cylinder->getAxis(), { 0, 1, 0 }, tolerance);
  expectNear("center", cylinder->getWorldSupport().center, { 1, 2, 3 }, tolerance);

  const auto& bounds = cylinder->getBoundingBox();
  EXPECT_NEAR(bounds.minX, 0.5f, tolerance);
  EXPECT_NEAR(bounds.maxX, 1.5f, tolerance);
  EXPECT_NEAR(bounds.minY, 1.5f, tolerance);
  EXPECT_NEAR(bounds.maxY, 2.5f, tolerance);
  EXPECT_NEAR(bounds.minZ, 2.5f, tolerance);
  EXPECT_NEAR(bounds.maxZ, 3.5f, tolerance);
}

TEST(CylinderCollider, TheSupportPointIsTheCapCenterAlongTheAxisAndTheRimOtherwise)
{
  const auto [object, cylinder] = makeCylinder({ 0, 1, 0 });

  expectNear("top", cylinder->findFurthestPoint({ 0, 1, 0 }), { 0, 1.5f, 0 }, tolerance);
  expectNear("bottom", cylinder->findFurthestPoint({ 0, -1, 0 }), { 0, 0.5f, 0 }, tolerance);

  // Square to the axis ties between the caps and takes the +axis one.
  expectNear("side", cylinder->findFurthestPoint({ 1, 0, 0 }), { 0.5f, 1.5f, 0 }, tolerance);

  const glm::vec3 up = glm::normalize(glm::vec3(1, 1, 0));
  expectNear("oblique up", cylinder->findFurthestPoint(up), { 0.5f, 1.5f, 0 }, tolerance);

  const glm::vec3 down = glm::normalize(glm::vec3(0, -1, 2));
  expectNear("oblique down", cylinder->findFurthestPoint(down), { 0, 0.5f, 0.5f }, tolerance);

  expectNear("scaled direction", cylinder->findFurthestPoint({ 0, 10, 0 }), { 0, 1.5f, 0 }, tolerance);
  expectNear("scaled oblique", cylinder->findFurthestPoint(up * 7.0f), { 0.5f, 1.5f, 0 }, tolerance);
  expectNear("zero direction", cylinder->findFurthestPoint({ 0, 0, 0 }), { 0, 1, 0 }, tolerance);
}

TEST(CylinderCollider, TheSupportStructAnswersFromItsOwnFields)
{
  CylinderSupport support;
  support.center = { 1, 2, 3 };
  support.axis = { 1, 0, 0 };
  support.halfHeight = 2.0f;
  support.radius = 0.5f;

  expectNear("along", support.furthestPoint({ 3, 0, 0 }), { 3, 2, 3 }, tolerance);
  expectNear("against", support.furthestPoint({ -3, 0, 0 }), { -1, 2, 3 }, tolerance);
  expectNear("rim", support.furthestPoint({ 1, 1, 0 }), { 3, 2.5f, 3 }, tolerance);
  expectNear("none", support.furthestPoint({ 0, 0, 0 }), { 1, 2, 3 }, tolerance);
}

TEST(CylinderCollider, TransformRotationTurnsTheAxis)
{
  const auto [object, cylinder] = makeCylinder();
  transformOf(object)->setRotation({ 0, 0, 90 });

  // Turning +y by 90 degrees about z gives -x.
  expectNear("axis", cylinder->getAxis(), { -1, 0, 0 }, tolerance);

  const auto& bounds = cylinder->getBoundingBox();
  EXPECT_NEAR(bounds.minX, -0.5f, tolerance);
  EXPECT_NEAR(bounds.maxX, 0.5f, tolerance);
  EXPECT_NEAR(bounds.minY, -0.5f, tolerance);
  EXPECT_NEAR(bounds.maxY, 0.5f, tolerance);

  // Positive control: a taller cylinder lying the same way swaps its extents.
  cylinder->setHeight(4.0f);
  const auto& tall = cylinder->getBoundingBox();
  EXPECT_NEAR(tall.maxX - tall.minX, 4.0f, tolerance);
  EXPECT_NEAR(tall.maxY - tall.minY, 1.0f, tolerance);
}

TEST(CylinderCollider, ATiltedCylinderHasTheExactBoundingBoxExtents)
{
  const auto [object, cylinder] = makeCylinder();
  cylinder->setHeight(4.0f);
  cylinder->setRadius(1.0f);
  transformOf(object)->setRotation({ 0, 0, 45 });

  const glm::vec3 axis = cylinder->getAxis();
  const float expectedX = halfExtent(2.0f, 1.0f, axis.x);
  const float expectedY = halfExtent(2.0f, 1.0f, axis.y);
  const float expectedZ = halfExtent(2.0f, 1.0f, axis.z);

  const auto& bounds = cylinder->getBoundingBox();
  EXPECT_NEAR(bounds.maxX, expectedX, 1e-3f);
  EXPECT_NEAR(bounds.minX, -expectedX, 1e-3f);
  EXPECT_NEAR(bounds.maxY, expectedY, 1e-3f);
  EXPECT_NEAR(bounds.minY, -expectedY, 1e-3f);
  EXPECT_NEAR(bounds.maxZ, expectedZ, 1e-3f);
  EXPECT_NEAR(bounds.minZ, -expectedZ, 1e-3f);

  // Positive control: the tilt widens x past the upright radius and past a plain cylinder of that height.
  EXPECT_GT(expectedX, 2.0f);
  EXPECT_NEAR(expectedZ, 1.0f, 1e-3f);
}

TEST(CylinderCollider, TheTransformAndColliderRotationsAddWithoutAParent)
{
  const auto [object, cylinder] = makeCylinder();
  transformOf(object)->setRotation({ 0, 0, 45 });
  cylinder->setRotation({ 0, 0, 45 });

  EXPECT_EQ(cylinder->getRotation(), glm::vec3(0, 0, 90));
  expectNear("axis", cylinder->getAxis(), { -1, 0, 0 }, tolerance);
}

TEST(CylinderCollider, TheOffsetStaysOnTheWorldAxes)
{
  const auto [object, cylinder] = makeCylinder({ 10, 0, 0 });
  transformOf(object)->setRotation({ 0, 0, 90 });
  cylinder->setPosition({ 1, 2, 3 });

  EXPECT_EQ(cylinder->getPosition(), glm::vec3(11, 2, 3));
  expectNear("center", cylinder->getWorldSupport().center, { 11, 2, 3 }, tolerance);
}

TEST(CylinderCollider, ObjectScaleSizesTheRadiusFromXzAndTheHeightFromY)
{
  const auto [object, cylinder] = makeCylinder({ 0, 0, 0 }, { 2, 3, -1 });

  // Radius 0.5 * max(2, 1) = 1; half height 0.5 * 3 = 1.5.
  EXPECT_NEAR(cylinder->getRadius(), 1.0f, tolerance);
  EXPECT_NEAR(cylinder->getHalfHeight(), 1.5f, tolerance);

  const auto& bounds = cylinder->getBoundingBox();
  EXPECT_NEAR(bounds.maxX, 1.0f, tolerance);
  EXPECT_NEAR(bounds.maxY, 1.5f, tolerance);

  transformOf(object)->setScale({ 1, -4, 3 });
  EXPECT_NEAR(cylinder->getRadius(), 1.5f, tolerance);
  EXPECT_NEAR(cylinder->getHalfHeight(), 2.0f, tolerance);
}

TEST(CylinderCollider, AChildComposesItsRotationThroughTheParent)
{
  auto parent = std::make_shared<Object>("Parent");
  transformOf(parent)->setPosition({ 10, 0, 0 });
  transformOf(parent)->setRotation({ 0, 0, 90 });

  auto child = std::make_shared<Object>("Child");
  child->setParent(parent);
  parent->addChild(child);
  const auto cylinder = std::make_shared<CylinderCollider>();
  child->addComponent(cylinder);

  expectNear("axis", cylinder->getAxis(), { -1, 0, 0 }, tolerance);

  const auto& bounds = cylinder->getBoundingBox();
  EXPECT_NEAR(bounds.minX, 9.5f, tolerance);
  EXPECT_NEAR(bounds.maxX, 10.5f, tolerance);

  cylinder->setRotation({ 0, 0, -90 });
  expectNear("cancelled axis", cylinder->getAxis(), { 0, 1, 0 }, tolerance);
}

TEST(CylinderCollider, ALocalRotationTurnsTheAxisToo)
{
  const auto [object, cylinder] = makeCylinder();
  cylinder->setRotation({ 90, 0, 0 });

  // Turning +y by 90 degrees about x gives +z.
  expectNear("axis", cylinder->getAxis(), { 0, 0, 1 }, tolerance);
}

TEST(CylinderCollider, TheCachedSupportFollowsEverySetterAndTheTransform)
{
  const auto [object, cylinder] = makeCylinder();
  EXPECT_NEAR(cylinder->getWorldSupport().halfHeight, 0.5f, tolerance);

  cylinder->setHeight(4.0f);
  EXPECT_NEAR(cylinder->getWorldSupport().halfHeight, 2.0f, tolerance);

  cylinder->setRadius(1.5f);
  EXPECT_NEAR(cylinder->getWorldSupport().radius, 1.5f, tolerance);

  cylinder->setPosition({ 2, 0, 0 });
  expectNear("moved center", cylinder->getWorldSupport().center, { 2, 0, 0 }, tolerance);

  cylinder->setRotation({ 0, 0, 90 });
  expectNear("turned axis", cylinder->getWorldSupport().axis, { -1, 0, 0 }, tolerance);

  transformOf(object)->setPosition({ 0, 5, 0 });
  expectNear("object moved center", cylinder->getWorldSupport().center, { 2, 5, 0 }, tolerance);

  // Positive control: nothing moved since, so the cache answers the same.
  expectNear("unchanged center", cylinder->getWorldSupport().center, { 2, 5, 0 }, tolerance);
}

TEST(CylinderCollider, LoadingAndUnpackingInvalidateTheCachedSupport)
{
  const auto [object, cylinder] = makeCylinder();
  EXPECT_NEAR(cylinder->getWorldSupport().radius, 0.5f, tolerance);

  const auto wide = customized();
  cylinder->loadFromJSON(wide->serialize());
  EXPECT_NEAR(cylinder->getWorldSupport().radius, 0.75f, tolerance);

  const auto [otherObject, other] = makeCylinder();
  EXPECT_NEAR(other->getWorldSupport().radius, 0.5f, tolerance);
  unpackInto(*other, packed(*wide));
  EXPECT_NEAR(other->getWorldSupport().radius, 0.75f, tolerance);
  EXPECT_NEAR(other->getWorldSupport().halfHeight, 1.75f, tolerance);
}

TEST(CylinderCollider, EverySetterInvalidatesAWarmBoundingBox)
{
  const auto [object, cylinder] = makeCylinder();
  EXPECT_NEAR(cylinder->getBoundingBox().maxX, 0.5f, tolerance);
  EXPECT_NEAR(cylinder->getBoundingBox().maxY, 0.5f, tolerance);

  cylinder->setRadius(1.0f);
  EXPECT_NEAR(cylinder->getBoundingBox().maxX, 1.0f, tolerance);

  cylinder->setHeight(4.0f);
  EXPECT_NEAR(cylinder->getBoundingBox().maxY, 2.0f, tolerance);

  cylinder->setPosition({ 3, 0, 0 });
  EXPECT_NEAR(cylinder->getBoundingBox().maxX, 4.0f, tolerance);

  cylinder->setPosition({ 0, 0, 0 });
  cylinder->setRotation({ 0, 0, 90 });
  EXPECT_NEAR(cylinder->getBoundingBox().maxX, 2.0f, tolerance);
  EXPECT_NEAR(cylinder->getBoundingBox().maxY, 1.0f, tolerance);
}

TEST(CylinderCollider, RadiusAndHeightClampAtZeroAndIgnoreNonFiniteInput)
{
  CylinderCollider cylinder;

  cylinder.setRadius(-3.0f);
  cylinder.setHeight(-1.0f);
  EXPECT_EQ(cylinder.getLocalRadius(), 0.0f);
  EXPECT_EQ(cylinder.getLocalHeight(), 0.0f);

  cylinder.setRadius(1.25f);
  cylinder.setHeight(3.0f);
  cylinder.setRadius(std::numeric_limits<float>::quiet_NaN());
  cylinder.setHeight(std::numeric_limits<float>::infinity());
  cylinder.setPosition({ std::numeric_limits<float>::infinity(), 0, 0 });
  cylinder.setRotation({ 0, std::numeric_limits<float>::quiet_NaN(), 0 });

  EXPECT_EQ(cylinder.getLocalRadius(), 1.25f);
  EXPECT_EQ(cylinder.getLocalHeight(), 3.0f);
  EXPECT_EQ(cylinder.getLocalPosition(), glm::vec3(0));
  EXPECT_EQ(cylinder.getLocalRotation(), glm::vec3(0));
}

TEST(CylinderCollider, StartingAndStoppingRevertTheCachedSupportToTheAuthoredValues)
{
  // Started and stopped on the component alone, so the transform's update id does not move and only the
  // collider's own overrides can refresh the cache.
  const auto [object, cylinder] = makeCylinder();
  cylinder->start();

  cylinder->setHeight(6.0f);
  EXPECT_NEAR(cylinder->getWorldSupport().halfHeight, 3.0f, tolerance);
  EXPECT_NEAR(cylinder->getBoundingBox().maxY, 3.0f, tolerance);

  cylinder->stop();
  EXPECT_NEAR(cylinder->getWorldSupport().halfHeight, 0.5f, tolerance);
  EXPECT_NEAR(cylinder->getBoundingBox().maxY, 0.5f, tolerance);

  cylinder->start();
  EXPECT_NEAR(cylinder->getWorldSupport().halfHeight, 0.5f, tolerance);
  EXPECT_NEAR(cylinder->getBoundingBox().maxY, 0.5f, tolerance);
}

namespace {
  void addGround(const fixtures::Scene& scene)
  {
    const auto ground = fixtures::addObject(scene, "Ground", { 0, 0, 0 });
    fixtures::transformOf(ground)->setScale({ 10, 1, 10 });
    fixtures::addBoxCollider(ground);
  }

  // Drops a body that starts overlapping the floor's top face (y = 0.5) and returns where it ends up.
  float heightAfterDrop(const bool cylinder)
  {
    const auto scene = fixtures::makeScene();
    addGround(scene);

    const auto falling = fixtures::addObject(scene, "Falling", { 0, 1.0f, 0 });
    if (cylinder)
    {
      fixtures::addCylinderCollider(falling, 0.5f, 1.0f);
    }
    else
    {
      fixtures::addSphereCollider(falling, 0.5f);
    }
    physicsFixtures::addBody(falling, true);

    CollisionSystem collisionSystem;
    for (int tick = 0; tick < 100; ++tick)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, physicsFixtures::dt);
      collisionSystem.fixedUpdate(*scene.objectManager, physicsFixtures::dt);
    }

    return fixtures::transformOf(falling)->getPosition().y;
  }
}

TEST(CylinderCollider, TakesPartInNoCollisionPair)
{
  // The cylinder falls straight through the floor without a crash.
  EXPECT_LT(heightAfterDrop(true), -2.0f);

  // Positive control: a sphere of the same size from the same place is held up by the floor.
  EXPECT_GT(heightAfterDrop(false), 0.0f);
}
