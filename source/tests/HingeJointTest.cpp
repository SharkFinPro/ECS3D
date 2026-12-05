#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"

#include <Protocol.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  constexpr float tolerance = 1e-5f;

  const float notANumber = std::numeric_limits<float>::quiet_NaN();
  const float infinity = std::numeric_limits<float>::infinity();

  uuids::uuid someUUID()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }

  void expectNear(const char* what, const glm::vec3& actual, const glm::vec3& expected)
  {
    EXPECT_NEAR(actual.x, expected.x, tolerance) << what;
    EXPECT_NEAR(actual.y, expected.y, tolerance) << what;
    EXPECT_NEAR(actual.z, expected.z, tolerance) << what;
  }

  std::shared_ptr<HingeJoint> customized()
  {
    auto joint = std::make_shared<HingeJoint>();
    joint->setConnectedObject(someUUID());
    joint->setAnchor(glm::vec3(1.0f, -2.0f, 0.5f));
    joint->setAxis(glm::vec3(0.0f, 0.0f, 3.0f));
    joint->setCollideConnected(true);
    joint->setBearingDamping(2.5f);
    joint->setLimitsEnabled(true);
    joint->setLowerLimit(-30.0f);
    joint->setUpperLimit(60.0f);

    return joint;
  }

  void expectSameJoint(const HingeJoint& actual, const HingeJoint& expected)
  {
    EXPECT_EQ(actual.getConnectedObject(), expected.getConnectedObject());
    expectNear("anchor", actual.getAnchor(), expected.getAnchor());
    expectNear("axis", actual.getAxis(), expected.getAxis());
    EXPECT_EQ(actual.getCollideConnected(), expected.getCollideConnected());
    EXPECT_NEAR(actual.getBearingDamping(), expected.getBearingDamping(), tolerance);
    EXPECT_EQ(actual.getLimitsEnabled(), expected.getLimitsEnabled());
    EXPECT_NEAR(actual.getLowerLimit(), expected.getLowerLimit(), tolerance);
    EXPECT_NEAR(actual.getUpperLimit(), expected.getUpperLimit(), tolerance);
  }

  net::Message packed(const HingeJoint& joint)
  {
    net::Message message(net::MessageType::undefined);
    joint.pack(message);

    return message;
  }

  // pack writes the type discriminator first; unpack expects the reader positioned after it.
  void unpackInto(HingeJoint& joint, const net::Message& message)
  {
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    joint.unpack(reader);
  }

  net::Message packedFields(const uuids::uuid& connectedObject, const glm::vec3& anchor, const glm::vec3& axis,
                            const bool collideConnected, const float bearingDamping, const float lowerLimit = -45.0f,
                            const float upperLimit = 45.0f)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::hingeJoint);
    message.write(connectedObject);
    message.write(anchor);
    message.write(axis);
    message.write(collideConnected);
    message.write(bearingDamping);
    message.write(false);
    message.write(lowerLimit);
    message.write(upperLimit);

    return message;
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

  std::shared_ptr<HingeJoint> jointOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<HingeJoint>(ComponentType::hingeJoint);
  }

  struct Cart {
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<Object> root;
    std::shared_ptr<Object> chassis;
    std::shared_ptr<Object> wheel;
    std::shared_ptr<HingeJoint> joint;

    explicit Cart(const uuids::uuid& wheelConnectedTo = {})
    {
      root = fixtures::addObject(scene, "Root");
      chassis = fixtures::addChildObject(scene, "Chassis", root);
      wheel = fixtures::addChildObject(scene, "Wheel", root);

      joint = std::make_shared<HingeJoint>();
      joint->setConnectedObject(wheelConnectedTo.is_nil() ? chassis->getUUID() : wheelConnectedTo);
      joint->setAnchor(glm::vec3(0.0f, 1.0f, 0.0f));
      wheel->addComponent(joint);
    }
  };
}

TEST(HingeJoint, ItStartsWithItsDefaults)
{
  const HingeJoint joint;

  EXPECT_TRUE(joint.getConnectedObject().is_nil());
  expectNear("anchor", joint.getAnchor(), glm::vec3(0));
  expectNear("axis", joint.getAxis(), glm::vec3(1, 0, 0));
  EXPECT_FALSE(joint.getCollideConnected());
  EXPECT_EQ(joint.getBearingDamping(), 0.0f);
  EXPECT_FALSE(joint.getLimitsEnabled());
  EXPECT_EQ(joint.getLowerLimit(), -45.0f);
  EXPECT_EQ(joint.getUpperLimit(), 45.0f);
  EXPECT_EQ(joint.getType(), ComponentType::hingeJoint);
}

TEST(HingeJoint, ItsLimitsAreClampedToAHalfTurnIgnoreNonFiniteValuesAndKeepTheirOrder)
{
  HingeJoint joint;
  joint.setLowerLimit(90.0f);
  joint.setUpperLimit(-90.0f);

  EXPECT_EQ(joint.getLowerLimit(), 90.0f);
  EXPECT_EQ(joint.getUpperLimit(), -90.0f);

  joint.setLowerLimit(-500.0f);
  joint.setUpperLimit(500.0f);
  EXPECT_EQ(joint.getLowerLimit(), -180.0f);
  EXPECT_EQ(joint.getUpperLimit(), 180.0f);

  joint.setLowerLimit(notANumber);
  joint.setUpperLimit(infinity);
  EXPECT_EQ(joint.getLowerLimit(), -180.0f);
  EXPECT_EQ(joint.getUpperLimit(), 180.0f);
}

TEST(HingeJoint, ItsLimitsRoundTripThroughJsonAndTheWireAndAbsentKeysKeepTheirValues)
{
  const auto source = customized();

  HingeJoint viaJson;
  viaJson.loadFromJSON(source->serialize());
  expectSameJoint(viaJson, *source);
  EXPECT_TRUE(viaJson.getLimitsEnabled());
  EXPECT_EQ(viaJson.getLowerLimit(), -30.0f);
  EXPECT_EQ(viaJson.getUpperLimit(), 60.0f);

  HingeJoint viaWire;
  unpackInto(viaWire, packed(*source));
  expectSameJoint(viaWire, *source);

  viaJson.loadFromJSON(nlohmann::json{ { "type", "HingeJoint" } });
  EXPECT_TRUE(viaJson.getLimitsEnabled());
  EXPECT_EQ(viaJson.getLowerLimit(), -30.0f);

  viaJson.loadFromJSON(nlohmann::json{ { "lowerLimit", nullptr }, { "upperLimit", 400.0f } });
  EXPECT_EQ(viaJson.getLowerLimit(), -30.0f);
  EXPECT_EQ(viaJson.getUpperLimit(), 180.0f);
}

TEST(HingeJoint, UnpackRefusesANonFiniteLimit)
{
  HingeJoint target;

  EXPECT_THROW(unpackInto(target, packedFields(someUUID(), glm::vec3(0), glm::vec3(0, 1, 0), true, 1.0f, notANumber)),
               RefusedPayload);
  EXPECT_THROW(unpackInto(target, packedFields(someUUID(), glm::vec3(0), glm::vec3(0, 1, 0), true, 1.0f, 0.0f,
                                               infinity)),
               RefusedPayload);
  EXPECT_TRUE(target.getConnectedObject().is_nil());
  EXPECT_NO_THROW(unpackInto(target, packedFields(someUUID(), glm::vec3(0), glm::vec3(0, 1, 0), true, 1.0f, -5.0f,
                                                  5.0f)));
  EXPECT_EQ(target.getLowerLimit(), -5.0f);
}

TEST(HingeJoint, ItsSettersStoreFiniteValuesAndIgnoreUnusableOnes)
{
  HingeJoint joint;
  joint.setConnectedObject(someUUID());
  joint.setAnchor(glm::vec3(1, 2, 3));
  joint.setAxis(glm::vec3(3, 0, 4));
  joint.setCollideConnected(true);
  joint.setBearingDamping(3.0f);

  EXPECT_EQ(joint.getConnectedObject(), someUUID());
  EXPECT_TRUE(joint.getCollideConnected());
  EXPECT_NEAR(glm::length(joint.getAxis()), 1.0f, tolerance);
  expectNear("axis", joint.getAxis(), glm::vec3(0.6f, 0.0f, 0.8f));

  joint.setAnchor(glm::vec3(notANumber, 0, 0));
  joint.setAnchor(glm::vec3(0, infinity, 0));
  joint.setAxis(glm::vec3(0));
  joint.setAxis(glm::vec3(1e-7f, 0, 0));
  joint.setAxis(glm::vec3(notANumber, 1, 0));
  joint.setAxis(glm::vec3(0, infinity, 0));
  joint.setBearingDamping(notANumber);
  joint.setBearingDamping(infinity);

  expectNear("anchor", joint.getAnchor(), glm::vec3(1, 2, 3));
  expectNear("axis", joint.getAxis(), glm::vec3(0.6f, 0.0f, 0.8f));
  EXPECT_EQ(joint.getBearingDamping(), 3.0f);

  joint.setBearingDamping(-1.0f);

  EXPECT_EQ(joint.getBearingDamping(), 0.0f);
}

TEST(HingeJoint, AHugeFiniteAxisStillNormalizesThroughEveryPath)
{
  HingeJoint viaSetter;
  viaSetter.setAxis(glm::vec3(1e30f, 0, 0));
  expectNear("setter", viaSetter.getAxis(), glm::vec3(1, 0, 0));

  viaSetter.setAxis(glm::vec3(0, -3e38f, 3e38f));
  expectNear("setter diagonal", viaSetter.getAxis(), glm::vec3(0, -0.70710678f, 0.70710678f));

  HingeJoint viaJson;
  viaJson.loadFromJSON(nlohmann::json{ { "axis", { 0, 0, 1e30 } } });
  expectNear("json", viaJson.getAxis(), glm::vec3(0, 0, 1));

  HingeJoint viaWire;
  unpackInto(viaWire, packedFields({}, glm::vec3(0), glm::vec3(0, 2e30f, 0), false, 0.0f));
  expectNear("wire", viaWire.getAxis(), glm::vec3(0, 1, 0));
}

TEST(HingeJoint, TheRegistryCreatesOneByItsKey)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto component = registry.create("HingeJoint");
  ASSERT_NE(component, nullptr);
  EXPECT_NE(std::dynamic_pointer_cast<HingeJoint>(component), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::hingeJoint), "HingeJoint");
  EXPECT_EQ(componentTypeToString.at(ComponentType::hingeJoint), "Hinge Joint");
  EXPECT_EQ(component->getPackedType(), ComponentType::hingeJoint);
  EXPECT_GT(static_cast<uint8_t>(ComponentType::hingeJoint),
            static_cast<uint8_t>(ComponentType::SubComponentType_terrain));
  EXPECT_LT(static_cast<uint8_t>(ComponentType::hingeJoint), static_cast<uint8_t>(ComponentType::count));
}

TEST(HingeJoint, ItsJsonRoundTripsEveryFieldThroughTheRegistryByTypeName)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto source = customized();
  const auto saved = source->serialize();

  EXPECT_EQ(saved.at("type"), "HingeJoint");
  EXPECT_EQ(saved.at("connectedObject"), uuids::to_string(someUUID()));

  const auto created = registry.create(saved.at("type").get<std::string>());
  ASSERT_NE(created, nullptr);
  created->loadFromJSON(saved);

  const auto loaded = std::dynamic_pointer_cast<HingeJoint>(created);
  ASSERT_NE(loaded, nullptr);
  expectSameJoint(*loaded, *source);

  // Positive control: a default joint really differs from the one that was saved.
  const HingeJoint untouched;
  EXPECT_NE(untouched.getConnectedObject(), source->getConnectedObject());
  EXPECT_NE(untouched.getBearingDamping(), source->getBearingDamping());
  EXPECT_NE(untouched.getCollideConnected(), source->getCollideConnected());

  // A nil connection saves as an empty string and loads back nil.
  const auto nilSaved = HingeJoint().serialize();
  EXPECT_EQ(nilSaved.at("connectedObject"), "");
  created->loadFromJSON(nilSaved);
  EXPECT_TRUE(loaded->getConnectedObject().is_nil());
}

TEST(HingeJoint, AJsonBlobWithoutFieldsLoadsWithTheDefaults)
{
  HingeJoint loaded;
  loaded.loadFromJSON(nlohmann::json{ { "type", "HingeJoint" } });

  const HingeJoint defaults;
  expectSameJoint(loaded, defaults);
}

TEST(HingeJoint, ItsJsonLoadRefusesAMalformedConnectedObjectAndDropsBadValues)
{
  const auto source = customized();

  for (const nlohmann::json& bad : { nlohmann::json("not-a-uuid"), nlohmann::json(7) })
  {
    auto saved = source->serialize();
    saved["connectedObject"] = bad;
    saved["bearingDamping"] = 9.0f;

    HingeJoint loaded;
    EXPECT_THROW(loaded.loadFromJSON(saved), RefusedPayload) << bad.dump();

    const HingeJoint defaults;
    expectSameJoint(loaded, defaults);
  }

  auto dropped = source->serialize();
  dropped["anchor"] = nlohmann::json::array({ nullptr, 0, 0 });
  dropped["axis"] = nlohmann::json::array({ 0, 0, 0 });
  dropped["bearingDamping"] = nullptr;

  HingeJoint loaded;
  EXPECT_NO_THROW(loaded.loadFromJSON(dropped));

  EXPECT_EQ(loaded.getConnectedObject(), someUUID());
  expectNear("anchor", loaded.getAnchor(), glm::vec3(0));
  expectNear("axis", loaded.getAxis(), glm::vec3(1, 0, 0));
  EXPECT_EQ(loaded.getBearingDamping(), 0.0f);
}

TEST(HingeJoint, ItRoundTripsThroughTheWire)
{
  const auto source = customized();

  const auto message = packed(*source);
  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::hingeJoint);

  HingeJoint loaded;
  unpackInto(loaded, message);

  expectSameJoint(loaded, *source);

  const HingeJoint untouched;
  EXPECT_NE(untouched.getAnchor(), source->getAnchor());
}

TEST(HingeJoint, UnpackRefusesABadPayloadWithoutChangingAnything)
{
  HingeJoint target;
  target.setAnchor(glm::vec3(7, 8, 9));

  struct BadPayload {
    const char* name;
    glm::vec3 anchor;
    glm::vec3 axis;
    float bearingDamping;
  };

  const BadPayload badPayloads[] = {
    { "zero axis", glm::vec3(1, 2, 3), glm::vec3(0), 1.0f },
    { "non-finite axis", glm::vec3(1, 2, 3), glm::vec3(notANumber, 0, 1), 1.0f },
    { "non-finite anchor", glm::vec3(notANumber, 2, 3), glm::vec3(0, 1, 0), 1.0f },
    { "infinite anchor", glm::vec3(1, infinity, 3), glm::vec3(0, 1, 0), 1.0f },
    { "non-finite damping", glm::vec3(1, 2, 3), glm::vec3(0, 1, 0), notANumber }
  };

  for (const auto& bad : badPayloads)
  {
    const auto message = packedFields(someUUID(), bad.anchor, bad.axis, true, bad.bearingDamping);

    EXPECT_THROW(unpackInto(target, message), RefusedPayload) << bad.name;

    EXPECT_TRUE(target.getConnectedObject().is_nil()) << bad.name;
    expectNear("anchor", target.getAnchor(), glm::vec3(7, 8, 9));
    expectNear("axis", target.getAxis(), glm::vec3(1, 0, 0));
    EXPECT_FALSE(target.getCollideConnected()) << bad.name;
    EXPECT_EQ(target.getBearingDamping(), 0.0f) << bad.name;
  }

  // Positive control: a good payload through the same helper is accepted.
  const auto good = packedFields(someUUID(), glm::vec3(1, 2, 3), glm::vec3(0, 1, 0), true, 1.0f);
  EXPECT_NO_THROW(unpackInto(target, good));
  EXPECT_EQ(target.getConnectedObject(), someUUID());
}

TEST(HingeJoint, AnObjectWithOneRoundTripsThroughItsJson)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Wheel");
  const auto source = customized();
  object->addComponent(source);

  const auto saved = object->serialize();
  const auto loadedObject = std::make_shared<Object>(saved, scene.objectManager.get());

  const auto loaded = jointOf(loadedObject);
  ASSERT_NE(loaded, nullptr);
  expectSameJoint(*loaded, *source);
}

TEST(HingeJoint, AChildDoesNotInheritItsParentsJoint)
{
  const auto scene = fixtures::makeScene();
  const auto parent = fixtures::addObject(scene, "Parent");
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  const auto parentJoint = customized();
  parent->addComponent(parentJoint);

  EXPECT_EQ(jointOf(parent), parentJoint);
  EXPECT_EQ(child->getComponent<Component>(ComponentType::hingeJoint), nullptr);

  const auto childJoint = std::make_shared<HingeJoint>();
  child->addComponent(childJoint);

  EXPECT_EQ(jointOf(child), childJoint);
}

TEST(HingeJoint, ADuplicatePointsItsJointAtTheCopiedObject)
{
  Cart cart;

  cart.scene.objectManager->duplicateObject(cart.root);

  const auto copy = cart.scene.objectManager->getObjects().back();
  ASSERT_NE(copy, cart.root);

  const auto copiedChassis = childNamed(copy, "Chassis");
  const auto copiedWheel = childNamed(copy, "Wheel");
  ASSERT_NE(copiedChassis, nullptr);
  ASSERT_NE(copiedWheel, nullptr);

  const auto copiedJoint = jointOf(copiedWheel);
  ASSERT_NE(copiedJoint, nullptr);
  EXPECT_EQ(copiedJoint->getConnectedObject(), copiedChassis->getUUID());
  EXPECT_NE(copiedJoint->getConnectedObject(), cart.chassis->getUUID());
  expectNear("anchor", copiedJoint->getAnchor(), glm::vec3(0, 1, 0));

  // The original is untouched.
  EXPECT_EQ(cart.joint->getConnectedObject(), cart.chassis->getUUID());
  EXPECT_EQ(jointOf(cart.wheel), cart.joint);
}

TEST(HingeJoint, AnInstantiatedTreeRemapsItsJointToo)
{
  Cart cart;

  const auto data = cart.root->serialize();
  const auto instance = cart.scene.objectManager->instantiate(data);

  const auto instanceChassis = childNamed(instance, "Chassis");
  const auto instanceWheel = childNamed(instance, "Wheel");
  ASSERT_NE(instanceChassis, nullptr);
  ASSERT_NE(instanceWheel, nullptr);
  ASSERT_NE(jointOf(instanceWheel), nullptr);

  EXPECT_EQ(jointOf(instanceWheel)->getConnectedObject(), instanceChassis->getUUID());
  EXPECT_NE(instanceChassis->getUUID(), cart.chassis->getUUID());
}

TEST(HingeJoint, AJointNamingAnObjectOutsideTheCopiedTreeKeepsIt)
{
  const auto outside = someUUID();
  Cart cart(outside);

  cart.scene.objectManager->duplicateObject(cart.root);

  const auto copy = cart.scene.objectManager->getObjects().back();
  const auto copiedWheel = childNamed(copy, "Wheel");
  ASSERT_NE(copiedWheel, nullptr);
  ASSERT_NE(jointOf(copiedWheel), nullptr);

  EXPECT_EQ(jointOf(copiedWheel)->getConnectedObject(), outside);

  // Positive control: the copy's own uuids did change.
  EXPECT_NE(copiedWheel->getUUID(), cart.wheel->getUUID());
}

TEST(HingeJoint, ADuplicateGivenARootUuidPointsAJointAtTheRootToIt)
{
  Cart cart;
  cart.joint->setConnectedObject(cart.root->getUUID());

  const auto rootUUID = uuids::uuid::from_string("00000000-0000-4000-8000-000000000001").value();
  cart.scene.objectManager->duplicateObject(cart.root, &rootUUID);

  const auto copy = cart.scene.objectManager->getObjects().back();
  ASSERT_EQ(copy->getUUID(), rootUUID);

  const auto copiedWheel = childNamed(copy, "Wheel");
  ASSERT_NE(copiedWheel, nullptr);
  ASSERT_NE(jointOf(copiedWheel), nullptr);
  EXPECT_EQ(jointOf(copiedWheel)->getConnectedObject(), rootUUID);
}

TEST(HingeJoint, ADuplicateMadeWhileRunningPointsItsLiveJointAtTheCopiedObject)
{
  Cart cart;
  cart.scene.objectManager->start();

  cart.scene.objectManager->duplicateObject(cart.root);

  const auto copy = cart.scene.objectManager->getObjects().back();
  ASSERT_NE(copy, cart.root);

  const auto copiedChassis = childNamed(copy, "Chassis");
  const auto copiedWheel = childNamed(copy, "Wheel");
  ASSERT_NE(copiedChassis, nullptr);
  ASSERT_NE(copiedWheel, nullptr);
  ASSERT_NE(jointOf(copiedWheel), nullptr);

  EXPECT_EQ(jointOf(copiedWheel)->getConnectedObject(), copiedChassis->getUUID());
  EXPECT_EQ(cart.joint->getConnectedObject(), cart.chassis->getUUID());
}

TEST(HingeJoint, TheRemapMatchesAJointReferenceWrittenInBracedUpperCaseForm)
{
  Cart cart;
  const auto chassisText = uuids::to_string(cart.chassis->getUUID());

  std::string braced = "{";
  for (const char c : chassisText)
  {
    braced += static_cast<char>(c >= 'a' && c <= 'f' ? c - 'a' + 'A' : c);
  }
  braced += "}";

  ASSERT_TRUE(uuids::uuid::from_string(braced).has_value());

  auto data = cart.root->serialize();
  for (auto& child : data.at("children"))
  {
    for (auto& component : child.at("components"))
    {
      if (component.at("type") == "HingeJoint")
      {
        component["connectedObject"] = braced;
      }
    }
  }

  const auto instance = cart.scene.objectManager->instantiate(data);

  const auto instanceChassis = childNamed(instance, "Chassis");
  const auto instanceWheel = childNamed(instance, "Wheel");
  ASSERT_NE(instanceChassis, nullptr);
  ASSERT_NE(instanceWheel, nullptr);
  ASSERT_NE(jointOf(instanceWheel), nullptr);

  EXPECT_NE(instanceChassis->getUUID(), cart.chassis->getUUID());
  EXPECT_EQ(jointOf(instanceWheel)->getConnectedObject(), instanceChassis->getUUID());
}
