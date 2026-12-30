#include <gtest/gtest.h>

#include "TestScene.h"
#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "objects/Object.h"
#include "objects/components/Camera.h"
#include "objects/components/Component.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/Terrain.h"

#include <memory>

namespace {
  template<typename T>
  void expectFindAgreesWithGet(const Object& object, const ComponentType type)
  {
    EXPECT_EQ(object.findComponent<T>(type), object.getComponent<T>(type).get());
  }

  struct Family : fixtures::Scene {
    std::shared_ptr<Object> parent;
    std::shared_ptr<Object> child;
  };

  Family makeFamily()
  {
    Family family;
    family.parent = addObject(family, "Parent");
    family.child = addChildObject(family, "Child", family.parent);

    return family;
  }
}

TEST(ComponentLookup, GetComponentReachesTheParentForARigidBody)
{
  const auto family = makeFamily();
  family.parent->addComponent(std::make_shared<RigidBody>());

  // Deliberate: physics drives a child from the nearest ancestor's body.
  EXPECT_NE(family.child->getComponent<RigidBody>(ComponentType::rigidBody), nullptr);
}

TEST(ComponentLookup, GetComponentsReportsOnlyWhatTheObjectOwns)
{
  const auto family = makeFamily();
  family.parent->addComponent(std::make_shared<RigidBody>());

  // The distinction the editor's Add Component list turns on: asking what the child can reach would
  // hide Rigid Body on every child of an object that has one.
  EXPECT_FALSE(family.child->getComponents().contains(ComponentType::rigidBody));
  EXPECT_TRUE(family.parent->getComponents().contains(ComponentType::rigidBody));
}

TEST(ComponentLookup, NoOtherComponentTypeReachesThroughTheParent)
{
  const auto family = makeFamily();
  family.parent->addComponent(std::make_shared<Camera>());

  EXPECT_EQ(family.child->getComponent<Camera>(ComponentType::camera), nullptr);
}

TEST(ComponentTypeTables, EveryPackedTypeCanBeBuiltAndNamed)
{
  const auto componentRegistry = std::make_shared<ComponentRegistry>();
  registerDataComponents(*componentRegistry);

  // componentTypeToRegistryKey is now two things: the factory lookup unpack uses, and the authority on
  // whether a discriminator off the wire names a component at all. A type added to one table and not the
  // other stops being a defect you notice - its edits are just dropped as malformed - so the tables are
  // pinned against each other and against the registry here.
  for (const auto& [type, key] : componentTypeToRegistryKey)
  {
    EXPECT_NE(componentRegistry->create(key), nullptr) << "no factory registered for " << key;
    EXPECT_TRUE(componentTypeToString.contains(type)) << "no display name for " << key;
  }

  EXPECT_EQ(componentTypeToRegistryKey.size(), componentTypeToString.size());

  // The parent collider type is deliberately in neither: colliders pack their shape, never this.
  EXPECT_FALSE(componentTypeToRegistryKey.contains(ComponentType::collider));
}

TEST(ComponentTypeTables, EveryBuiltComponentPacksTheTypeItWasBuiltFor)
{
  const auto componentRegistry = std::make_shared<ComponentRegistry>();
  registerDataComponents(*componentRegistry);

  // The other half of the pairing: a component's own getPackedType has to round-trip back to the key it
  // was created from, or an unpack that checks the discriminator against the component would reject an
  // edit the editor legitimately sent.
  for (const auto& [type, key] : componentTypeToRegistryKey)
  {
    const auto component = componentRegistry->create(key);
    ASSERT_NE(component, nullptr) << key;
    EXPECT_EQ(component->getPackedType(), type) << key;
  }
}

TEST(ComponentLookup, AClassTheHeldComponentIsNotReturnsNull)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Box");
  const auto box = fixtures::addBoxCollider(object);

  EXPECT_EQ(object->getComponent<Terrain>(ComponentType::collider), nullptr);
  EXPECT_EQ(object->getComponent<BoxCollider>(ComponentType::collider), box);
  EXPECT_EQ(object->getComponent<Collider>(ComponentType::collider), box);
}

TEST(ComponentLookup, FollowsAComponentBeingRemovedAndAddedAgain)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Object");
  const auto first = std::make_shared<Camera>();
  object->addComponent(first);
  ASSERT_EQ(object->getComponent<Camera>(ComponentType::camera), first);

  object->removeComponent(first);
  EXPECT_EQ(object->getComponent<Camera>(ComponentType::camera), nullptr);

  const auto second = std::make_shared<Camera>();
  object->addComponent(second);
  EXPECT_EQ(object->getComponent<Camera>(ComponentType::camera), second);
}

TEST(ComponentLookup, ASecondComponentOfATypeDoesNotReplaceTheFirst)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Object");
  const auto first = std::make_shared<Camera>();
  object->addComponent(first);
  object->addComponent(std::make_shared<Camera>());

  EXPECT_EQ(object->getComponent<Camera>(ComponentType::camera), first);
}

TEST(ComponentLookup, ARigidBodyIsInheritedFromTheNearestAncestorThatHasOne)
{
  const auto scene = fixtures::makeScene();
  const auto root = addObject(scene, "Root");
  const auto child = addChildObject(scene, "Child", root);
  const auto grandchild = addChildObject(scene, "Grandchild", child);
  const auto leaf = addChildObject(scene, "Leaf", grandchild);
  EXPECT_EQ(leaf->getComponent<RigidBody>(ComponentType::rigidBody), nullptr);

  const auto rootBody = fixtures::addRigidBody(root);
  EXPECT_EQ(leaf->getComponent<RigidBody>(ComponentType::rigidBody), rootBody);

  const auto childBody = fixtures::addRigidBody(child);
  EXPECT_EQ(leaf->getComponent<RigidBody>(ComponentType::rigidBody), childBody);

  child->removeComponent(childBody);
  EXPECT_EQ(leaf->getComponent<RigidBody>(ComponentType::rigidBody), rootBody);
}

TEST(ComponentLookup, RemovingAComponentLeavesTheOthersFindable)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Object");
  const auto transform = object->getComponent<Transform>(ComponentType::transform);
  const auto box = fixtures::addBoxCollider(object);
  const auto camera = std::make_shared<Camera>();
  object->addComponent(camera);
  const auto body = fixtures::addRigidBody(object);

  object->removeComponent(camera);

  EXPECT_EQ(object->getComponent<Camera>(ComponentType::camera), nullptr);
  EXPECT_EQ(object->getComponent<Transform>(ComponentType::transform), transform);
  EXPECT_EQ(object->getComponent<BoxCollider>(ComponentType::collider), box);
  EXPECT_EQ(object->getComponent<RigidBody>(ComponentType::rigidBody), body);
}

TEST(ComponentLookup, FindComponentAgreesWithGetComponentForOwnMissingAndWrongClass)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Box");
  const auto box = fixtures::addBoxCollider(object);

  EXPECT_EQ(object->findComponent<BoxCollider>(ComponentType::collider), box.get());
  EXPECT_EQ(object->findComponent<Collider>(ComponentType::collider), box.get());
  EXPECT_EQ(object->findComponent<Terrain>(ComponentType::collider), nullptr);
  EXPECT_EQ(object->findComponent<Camera>(ComponentType::camera), nullptr);
  EXPECT_EQ(object->findComponent<RigidBody>(ComponentType::rigidBody), nullptr);

  expectFindAgreesWithGet<BoxCollider>(*object, ComponentType::collider);
  expectFindAgreesWithGet<Collider>(*object, ComponentType::collider);
  expectFindAgreesWithGet<Terrain>(*object, ComponentType::collider);
  expectFindAgreesWithGet<Camera>(*object, ComponentType::camera);
  expectFindAgreesWithGet<Transform>(*object, ComponentType::transform);
}

TEST(ComponentLookup, FindComponentFollowsAComponentBeingRemovedAndAddedAgain)
{
  const auto scene = fixtures::makeScene();
  const auto object = addObject(scene, "Object");
  const auto first = std::make_shared<Camera>();
  object->addComponent(first);
  ASSERT_EQ(object->findComponent<Camera>(ComponentType::camera), first.get());

  object->removeComponent(first);
  EXPECT_EQ(object->findComponent<Camera>(ComponentType::camera), nullptr);

  const auto second = std::make_shared<Camera>();
  object->addComponent(second);
  EXPECT_EQ(object->findComponent<Camera>(ComponentType::camera), second.get());
}

TEST(ComponentLookup, FindComponentInheritsARigidBodyThroughSeveralAncestors)
{
  const auto scene = fixtures::makeScene();
  const auto root = addObject(scene, "Root");
  const auto child = addChildObject(scene, "Child", root);
  const auto grandchild = addChildObject(scene, "Grandchild", child);
  const auto leaf = addChildObject(scene, "Leaf", grandchild);
  const auto rootBody = fixtures::addRigidBody(root);
  EXPECT_EQ(leaf->findComponent<RigidBody>(ComponentType::rigidBody), rootBody.get());

  const auto childBody = fixtures::addRigidBody(child);
  EXPECT_EQ(leaf->findComponent<RigidBody>(ComponentType::rigidBody), childBody.get());
  expectFindAgreesWithGet<RigidBody>(*leaf, ComponentType::rigidBody);

  child->removeComponent(childBody);
  EXPECT_EQ(leaf->findComponent<RigidBody>(ComponentType::rigidBody), rootBody.get());
}

TEST(ComponentLookup, TheRigidBodyFallbackFollowsReparentingAndADestroyedParent)
{
  const auto child = std::make_shared<Object>("Child");
  const auto grandchild = std::make_shared<Object>("Grandchild");
  grandchild->setParent(child);

  auto first = std::make_shared<Object>("First");
  const auto firstBody = fixtures::addRigidBody(first);
  auto second = std::make_shared<Object>("Second");
  const auto secondBody = fixtures::addRigidBody(second);

  child->setParent(first);
  EXPECT_EQ(grandchild->findComponent<RigidBody>(ComponentType::rigidBody), firstBody.get());

  child->setParent(second);
  EXPECT_EQ(grandchild->findComponent<RigidBody>(ComponentType::rigidBody), secondBody.get());

  child->setParent(nullptr);
  EXPECT_EQ(grandchild->findComponent<RigidBody>(ComponentType::rigidBody), nullptr);

  child->setParent(first);
  ASSERT_EQ(grandchild->findComponent<RigidBody>(ComponentType::rigidBody), firstBody.get());

  // The child outlives its parent; the component itself is still held here.
  first.reset();
  EXPECT_EQ(grandchild->findComponent<RigidBody>(ComponentType::rigidBody), nullptr);
  EXPECT_EQ(grandchild->getComponent<RigidBody>(ComponentType::rigidBody), nullptr);
}
