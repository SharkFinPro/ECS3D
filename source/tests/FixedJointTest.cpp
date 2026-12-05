#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/FixedJoint.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  uuids::uuid someUUID()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }

  std::shared_ptr<FixedJoint> customized()
  {
    auto joint = std::make_shared<FixedJoint>();
    joint->setConnectedObject(someUUID());
    joint->setCollideConnected(true);

    return joint;
  }

  void expectSameJoint(const FixedJoint& actual, const FixedJoint& expected)
  {
    EXPECT_EQ(actual.getConnectedObject(), expected.getConnectedObject());
    EXPECT_EQ(actual.getCollideConnected(), expected.getCollideConnected());
  }

  std::shared_ptr<Object> childNamed(const std::shared_ptr<Object>& parent, const std::string& name)
  {
    for (const auto& child : parent->getChildren())
    {
      if (child->getName() == name)
      {
        return child;
      }
    }

    return nullptr;
  }

  std::shared_ptr<FixedJoint> jointOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<FixedJoint>(ComponentType::fixedJoint);
  }

  struct Weld {
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<Object> root;
    std::shared_ptr<Object> chassis;
    std::shared_ptr<Object> wheel;
    std::shared_ptr<FixedJoint> joint;

    explicit Weld(const uuids::uuid& wheelConnectedTo = {})
    {
      root = fixtures::addObject(scene, "Root");
      chassis = fixtures::addChildObject(scene, "Chassis", root);
      wheel = fixtures::addChildObject(scene, "Wheel", root);

      joint = std::make_shared<FixedJoint>();
      joint->setConnectedObject(wheelConnectedTo.is_nil() ? chassis->getUUID() : wheelConnectedTo);
      wheel->addComponent(joint);
    }
  };
}

TEST(FixedJoint, ItStartsWithItsDefaults)
{
  const FixedJoint joint;

  EXPECT_TRUE(joint.getConnectedObject().is_nil());
  EXPECT_FALSE(joint.getCollideConnected());
  EXPECT_EQ(joint.getPackedType(), ComponentType::fixedJoint);
}

TEST(FixedJoint, TheRegistryCreatesOneByItsKeyAndTheTypeMapsAgree)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto component = registry.create("FixedJoint");
  ASSERT_NE(component, nullptr);
  EXPECT_NE(std::dynamic_pointer_cast<FixedJoint>(component), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::fixedJoint), "FixedJoint");
  EXPECT_EQ(componentTypeToString.at(ComponentType::fixedJoint), "Fixed Joint");
  EXPECT_EQ(component->getPackedType(), ComponentType::fixedJoint);

  // The packed value is the wire discriminator, so it sits after every existing type.
  EXPECT_GT(static_cast<uint8_t>(ComponentType::fixedJoint),
            static_cast<uint8_t>(ComponentType::SubComponentType_cylinderCollider));
  EXPECT_LT(static_cast<uint8_t>(ComponentType::fixedJoint), static_cast<uint8_t>(ComponentType::count));

  // Positive control: another key does not make one.
  EXPECT_EQ(std::dynamic_pointer_cast<FixedJoint>(registry.create("HingeJoint")), nullptr);
}

TEST(FixedJoint, ItsJsonRoundTripsEveryFieldThroughTheRegistryByTypeName)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto source = customized();
  const auto saved = source->serialize();

  EXPECT_EQ(saved.at("type"), "FixedJoint");
  EXPECT_EQ(saved.at("connectedObject"), uuids::to_string(someUUID()));

  const auto created = registry.create(saved.at("type").get<std::string>());
  ASSERT_NE(created, nullptr);
  created->loadFromJSON(saved);

  const auto loaded = std::dynamic_pointer_cast<FixedJoint>(created);
  ASSERT_NE(loaded, nullptr);
  expectSameJoint(*loaded, *source);

  // Positive control: a default joint really differs from the one that was saved.
  const FixedJoint untouched;
  EXPECT_NE(untouched.getConnectedObject(), source->getConnectedObject());
  EXPECT_NE(untouched.getCollideConnected(), source->getCollideConnected());

  // An empty string is nil.
  const auto nilSaved = FixedJoint().serialize();
  EXPECT_EQ(nilSaved.at("connectedObject"), "");
  created->loadFromJSON(nilSaved);
  EXPECT_TRUE(loaded->getConnectedObject().is_nil());
}

TEST(FixedJoint, AbsentKeysKeepTheCurrentValues)
{
  FixedJoint joint;
  joint.loadFromJSON(customized()->serialize());

  joint.loadFromJSON(nlohmann::json{ { "type", "FixedJoint" } });
  expectSameJoint(joint, *customized());

  joint.loadFromJSON(nlohmann::json{ { "connectedObject", "" } });
  EXPECT_TRUE(joint.getConnectedObject().is_nil());
  EXPECT_TRUE(joint.getCollideConnected());
}

TEST(FixedJoint, ItsJsonLoadRefusesAMalformedConnectedObjectAndChangesNothing)
{
  for (const nlohmann::json& bad : { nlohmann::json("not-a-uuid"), nlohmann::json(7) })
  {
    FixedJoint joint;
    joint.setConnectedObject(someUUID());

    auto saved = customized()->serialize();
    saved["connectedObject"] = bad;
    saved["collideConnected"] = true;

    EXPECT_THROW(joint.loadFromJSON(saved), RefusedPayload) << bad.dump();
    EXPECT_EQ(joint.getConnectedObject(), someUUID());
    EXPECT_FALSE(joint.getCollideConnected()) << bad.dump();
  }

  // Positive control: the same blob with a good uuid loads.
  FixedJoint joint;
  EXPECT_NO_THROW(joint.loadFromJSON(customized()->serialize()));
  EXPECT_TRUE(joint.getCollideConnected());
}

TEST(FixedJoint, ItsJsonLoadThrowsOnANonBoolCollideConnected)
{
  FixedJoint joint;
  EXPECT_THROW(joint.loadFromJSON({ { "collideConnected", "x" } }), nlohmann::json::exception);
  EXPECT_FALSE(joint.getCollideConnected());

  // Positive control: a bool loads.
  EXPECT_NO_THROW(joint.loadFromJSON({ { "collideConnected", true } }));
  EXPECT_TRUE(joint.getCollideConnected());
}

TEST(FixedJoint, ItRoundTripsThroughTheWire)
{
  const auto source = customized();

  net::Message message(net::MessageType::undefined);
  source->pack(message);

  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::fixedJoint);

  FixedJoint loaded;
  loaded.unpack(reader);
  expectSameJoint(loaded, *source);

  const FixedJoint untouched;
  EXPECT_NE(untouched.getConnectedObject(), source->getConnectedObject());
}

TEST(FixedJoint, AnObjectWithOneRoundTripsThroughItsJson)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Wheel");
  const auto source = customized();
  object->addComponent(source);

  const auto loadedObject = std::make_shared<Object>(object->serialize(), scene.objectManager.get());

  const auto loaded = jointOf(loadedObject);
  ASSERT_NE(loaded, nullptr);
  expectSameJoint(*loaded, *source);
}

TEST(FixedJoint, ADuplicatePointsItsJointAtTheCopiedObject)
{
  Weld weld;

  weld.scene.objectManager->duplicateObject(weld.root);

  const auto copy = weld.scene.objectManager->getObjects().back();
  ASSERT_NE(copy, weld.root);

  const auto copiedChassis = childNamed(copy, "Chassis");
  const auto copiedWheel = childNamed(copy, "Wheel");
  ASSERT_NE(copiedChassis, nullptr);
  ASSERT_NE(copiedWheel, nullptr);
  ASSERT_NE(jointOf(copiedWheel), nullptr);

  EXPECT_EQ(jointOf(copiedWheel)->getConnectedObject(), copiedChassis->getUUID());
  EXPECT_NE(jointOf(copiedWheel)->getConnectedObject(), weld.chassis->getUUID());

  // The original is untouched.
  EXPECT_EQ(weld.joint->getConnectedObject(), weld.chassis->getUUID());
}

TEST(FixedJoint, AnInstantiatedTreeRemapsItsJointToo)
{
  Weld weld;

  const auto instance = weld.scene.objectManager->instantiate(weld.root->serialize());

  const auto instanceChassis = childNamed(instance, "Chassis");
  const auto instanceWheel = childNamed(instance, "Wheel");
  ASSERT_NE(instanceChassis, nullptr);
  ASSERT_NE(instanceWheel, nullptr);
  ASSERT_NE(jointOf(instanceWheel), nullptr);

  EXPECT_EQ(jointOf(instanceWheel)->getConnectedObject(), instanceChassis->getUUID());
  EXPECT_NE(instanceChassis->getUUID(), weld.chassis->getUUID());
}

TEST(FixedJoint, AJointNamingAnObjectOutsideTheCopiedTreeKeepsIt)
{
  const auto outside = someUUID();
  Weld weld(outside);

  weld.scene.objectManager->duplicateObject(weld.root);
  const auto duplicated = childNamed(weld.scene.objectManager->getObjects().back(), "Wheel");

  const auto instance = weld.scene.objectManager->instantiate(weld.root->serialize());
  const auto instantiated = childNamed(instance, "Wheel");

  for (const auto& copiedWheel : { duplicated, instantiated })
  {
    ASSERT_NE(copiedWheel, nullptr);
    ASSERT_NE(jointOf(copiedWheel), nullptr);
    EXPECT_EQ(jointOf(copiedWheel)->getConnectedObject(), outside);

    // Positive control: the copy's own uuids did change.
    EXPECT_NE(copiedWheel->getUUID(), weld.wheel->getUUID());
  }
}

TEST(FixedJoint, ADuplicateMadeWhileRunningPointsItsLiveJointAtTheCopiedObject)
{
  Weld weld;
  weld.scene.objectManager->start();

  weld.scene.objectManager->duplicateObject(weld.root);

  const auto copy = weld.scene.objectManager->getObjects().back();
  ASSERT_NE(copy, weld.root);

  const auto copiedChassis = childNamed(copy, "Chassis");
  const auto copiedWheel = childNamed(copy, "Wheel");
  ASSERT_NE(copiedChassis, nullptr);
  ASSERT_NE(copiedWheel, nullptr);
  ASSERT_NE(jointOf(copiedWheel), nullptr);

  EXPECT_EQ(jointOf(copiedWheel)->getConnectedObject(), copiedChassis->getUUID());
  EXPECT_EQ(weld.joint->getConnectedObject(), weld.chassis->getUUID());
}
