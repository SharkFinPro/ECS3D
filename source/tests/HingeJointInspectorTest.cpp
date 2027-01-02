#include <gtest/gtest.h>

#include "TestScene.h"
#include <AddComponentOffer.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <ComponentRegistry.h>
#include <ObjectChoices.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/Terrain.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <uuid.h>

namespace {
  using namespace objectChoices;

  std::vector<std::string> labelsOf(const std::vector<Choice>& choices)
  {
    std::vector<std::string> labels;
    for (const auto& choice : choices)
    {
      labels.push_back(choice.label);
    }

    return labels;
  }

  std::string labelIn(const std::vector<Choice>& choices, const uuids::uuid& uuid)
  {
    for (const auto& choice : choices)
    {
      if (choice.uuid == uuid)
      {
        return choice.label;
      }
    }

    return {};
  }

  bool offers(const std::vector<Choice>& choices, const uuids::uuid& uuid)
  {
    for (const auto& choice : choices)
    {
      if (choice.uuid == uuid)
      {
        return true;
      }
    }

    return false;
  }
}

TEST(HingeJointChoices, WorldComesFirstWithTheNilUuid)
{
  const auto scene = fixtures::makeScene();
  const auto door = fixtures::addObject(scene, "Door");

  const auto choices = buildChoices(scene.objectManager.get(), { door->getUUID() }, worldLabel);

  ASSERT_FALSE(choices.empty());
  EXPECT_EQ(choices.front().label, worldLabel);
  EXPECT_TRUE(choices.front().uuid.is_nil());
}

TEST(HingeJointChoices, NoManagerStillOffersWorld)
{
  const auto choices = buildChoices(nullptr, {}, worldLabel);

  ASSERT_EQ(choices.size(), 1u);
  EXPECT_EQ(choices.front().label, worldLabel);
}

TEST(HingeJointChoices, ListsTheOtherObjectsInTreeOrderAndLeavesOutTheOwner)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto door = fixtures::addObject(scene, "Door");
  const auto crate = fixtures::addObject(scene, "Crate");

  const auto choices = buildChoices(scene.objectManager.get(), { door->getUUID() }, worldLabel);

  EXPECT_EQ(labelsOf(choices), (std::vector<std::string>{ worldLabel, "Frame", "Crate" }));
  EXPECT_TRUE(offers(choices, frame->getUUID()));
  EXPECT_TRUE(offers(choices, crate->getUUID()));
  EXPECT_FALSE(offers(choices, door->getUUID()));
}

TEST(HingeJointChoices, ChildrenFollowTheirParentAndCarryItsPath)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto hinge = fixtures::addChildObject(scene, "Hinge", frame);
  fixtures::addObject(scene, "Crate");
  const auto door = fixtures::addObject(scene, "Door");

  const auto choices = buildChoices(scene.objectManager.get(), { door->getUUID() }, worldLabel);

  EXPECT_EQ(labelsOf(choices), (std::vector<std::string>{ worldLabel, "Frame", "Frame / Hinge", "Crate" }));
  EXPECT_TRUE(offers(choices, hinge->getUUID()));
}

TEST(HingeJointChoices, ChildOwnerIsExcludedButItsParentStays)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto leaf = fixtures::addChildObject(scene, "Leaf", frame);

  const auto choices = buildChoices(scene.objectManager.get(), { leaf->getUUID() }, worldLabel);

  EXPECT_TRUE(offers(choices, frame->getUUID()));
  EXPECT_FALSE(offers(choices, leaf->getUUID()));
}

TEST(HingeJointChoices, DuplicateNamesGetAShortUuidSuffix)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "Crate");
  const auto second = fixtures::addObject(scene, "Crate");
  const auto lone = fixtures::addObject(scene, "Barrel");
  const auto owner = fixtures::addObject(scene, "Door");

  const auto choices = buildChoices(scene.objectManager.get(), { owner->getUUID() }, worldLabel);

  const auto firstLabel = labelIn(choices, first->getUUID());
  const auto secondLabel = labelIn(choices, second->getUUID());
  EXPECT_NE(firstLabel, secondLabel);
  EXPECT_EQ(firstLabel, "Crate (" + uuids::to_string(first->getUUID()).substr(0, 8) + ")");
  EXPECT_EQ(secondLabel, "Crate (" + uuids::to_string(second->getUUID()).substr(0, 8) + ")");
  EXPECT_EQ(labelIn(choices, lone->getUUID()), "Barrel");
}

TEST(HingeJointChoices, EveryExcludedObjectIsLeftOut)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  const auto third = fixtures::addObject(scene, "Third");

  const auto choices = buildChoices(scene.objectManager.get(), { first->getUUID(), second->getUUID() }, worldLabel);

  EXPECT_EQ(labelsOf(choices), (std::vector<std::string>{ worldLabel, "Third" }));
  EXPECT_TRUE(offers(choices, third->getUUID()));
  EXPECT_FALSE(offers(choices, first->getUUID()));
  EXPECT_FALSE(offers(choices, second->getUUID()));
}

TEST(HingeJointChoices, SameNamedChildrenUnderDifferentParentsNeedNoSuffix)
{
  const auto scene = fixtures::makeScene();
  const auto left = fixtures::addObject(scene, "Left");
  const auto right = fixtures::addObject(scene, "Right");
  const auto leftDoor = fixtures::addChildObject(scene, "Door", left);
  const auto rightDoor = fixtures::addChildObject(scene, "Door", right);
  const auto owner = fixtures::addObject(scene, "Owner");

  const auto choices = buildChoices(scene.objectManager.get(), { owner->getUUID() }, worldLabel);

  EXPECT_EQ(labelFor(scene.objectManager.get(), owner->getUUID(), leftDoor->getUUID(), worldLabel), "Left / Door");
  EXPECT_EQ(labelFor(scene.objectManager.get(), owner->getUUID(), rightDoor->getUUID(), worldLabel), "Right / Door");
  EXPECT_EQ(labelsOf(choices),
            (std::vector<std::string>{ worldLabel, "Left", "Left / Door", "Right", "Right / Door" }));
}

TEST(HingeJointChoices, WorldIsNotCountedAsADuplicateName)
{
  const auto scene = fixtures::makeScene();
  const auto lookalike = fixtures::addObject(scene, worldLabel);
  const auto owner = fixtures::addObject(scene, "Door");

  const auto choices = buildChoices(scene.objectManager.get(), { owner->getUUID() }, worldLabel);

  ASSERT_EQ(choices.size(), 2u);
  EXPECT_EQ(choices.front().label, worldLabel);
  EXPECT_EQ(choices.back().label, worldLabel);
  EXPECT_EQ(choices.back().uuid, lookalike->getUUID());
}

TEST(HingeJointChoices, LabelForNamesWorldAnObjectSelfAndAMissingUuid)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto door = fixtures::addObject(scene, "Door");
  const auto stranger = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  const auto* manager = scene.objectManager.get();

  EXPECT_EQ(labelFor(manager, door->getUUID(), uuids::uuid{}, worldLabel), worldLabel);
  EXPECT_EQ(labelFor(manager, door->getUUID(), frame->getUUID(), worldLabel), "Frame");
  EXPECT_EQ(labelFor(manager, door->getUUID(), stranger, worldLabel), missingLabel);
  EXPECT_EQ(labelFor(manager, door->getUUID(), door->getUUID(), worldLabel), selfLabel);
  EXPECT_EQ(labelFor(nullptr, door->getUUID(), frame->getUUID(), worldLabel), missingLabel);
}

TEST(HingeJointChoices, ClosedLabelMatchesTheOpenListEntry)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto hinge = fixtures::addChildObject(scene, "Hinge", frame);
  const auto owner = fixtures::addObject(scene, "Door");

  const auto choices = buildChoices(scene.objectManager.get(), { owner->getUUID() }, worldLabel);

  for (const auto& choice : choices)
  {
    if (choice.uuid.is_nil())
    {
      continue;
    }

    EXPECT_EQ(labelFor(scene.objectManager.get(), owner->getUUID(), choice.uuid, worldLabel), choice.label);
  }
  EXPECT_TRUE(offers(choices, hinge->getUUID()));
}

TEST(AddComponentOffer, HingeJointIsOfferedOnABodyAndNotOnATerrain)
{
  const auto scene = fixtures::makeScene();
  const auto body = fixtures::addObject(scene, "Body");
  fixtures::addBoxCollider(body);
  const auto terrain = fixtures::addObject(scene, "Ground");
  terrain->addComponent(std::make_shared<Terrain>());

  const auto hinge = std::ranges::find(addComponentOffer::entries, ComponentType::hingeJoint,
                                       &addComponentOffer::Entry::checkType);
  const auto rigid = std::ranges::find(addComponentOffer::entries, ComponentType::rigidBody,
                                       &addComponentOffer::Entry::checkType);
  ASSERT_NE(hinge, addComponentOffer::entries.end());
  ASSERT_NE(rigid, addComponentOffer::entries.end());

  EXPECT_TRUE(addComponentOffer::isOffered(*body, *hinge));
  EXPECT_TRUE(addComponentOffer::isOffered(*body, *rigid));
  EXPECT_FALSE(addComponentOffer::isOffered(*terrain, *hinge));
  EXPECT_FALSE(addComponentOffer::isOffered(*terrain, *rigid));

  const auto staticMesh = fixtures::addObject(scene, "Arch");
  staticMesh->addComponent(std::make_shared<StaticMeshCollider>());
  EXPECT_FALSE(addComponentOffer::isOffered(*staticMesh, *hinge));
  EXPECT_FALSE(addComponentOffer::isOffered(*staticMesh, *rigid));

  body->addComponent(std::make_shared<HingeJoint>());
  EXPECT_FALSE(addComponentOffer::isOffered(*body, *hinge));
}

TEST(AddComponentOffer, EveryEntryKeyIsARegistryKey)
{
  const auto scene = fixtures::makeScene();

  for (const auto& entry : addComponentOffer::entries)
  {
    EXPECT_NE(scene.componentRegistry->create(entry.key), nullptr) << entry.key;
  }

  const auto hinge = std::ranges::find(addComponentOffer::entries, ComponentType::hingeJoint,
                                       &addComponentOffer::Entry::checkType);
  ASSERT_NE(hinge, addComponentOffer::entries.end());
  EXPECT_STREQ(hinge->key, "HingeJoint");
  EXPECT_EQ(scene.componentRegistry->create(hinge->key)->getType(), ComponentType::hingeJoint);
}

TEST(AddComponentOffer, CylinderColliderFollowsCapsuleAndTakesTheOneColliderSlot)
{
  const auto scene = fixtures::makeScene();
  const auto plain = fixtures::addObject(scene, "Plain");
  const auto holder = fixtures::addObject(scene, "Holder");
  fixtures::addCylinderCollider(holder, 0.5f, 1.0f);

  const auto byKey = [](const std::string_view key)
  {
    return std::ranges::find_if(addComponentOffer::entries,
                                [key](const addComponentOffer::Entry& entry) { return key == entry.key; });
  };

  const auto cylinder = byKey("Cylinder");
  const auto capsule = byKey("Capsule");
  const auto box = byKey("Box");
  ASSERT_NE(cylinder, addComponentOffer::entries.end());
  ASSERT_NE(capsule, addComponentOffer::entries.end());
  ASSERT_NE(box, addComponentOffer::entries.end());

  EXPECT_STREQ(cylinder->label, "Cylinder Collider");
  EXPECT_EQ(cylinder, capsule + 1);
  EXPECT_EQ(cylinder->checkType, ComponentType::collider);

  EXPECT_TRUE(addComponentOffer::isOffered(*plain, *cylinder));
  EXPECT_FALSE(addComponentOffer::isOffered(*holder, *cylinder));
  EXPECT_FALSE(addComponentOffer::isOffered(*holder, *box));

  const auto created = scene.componentRegistry->create(cylinder->key);
  ASSERT_NE(created, nullptr);
  EXPECT_EQ(created->getSubType(), ComponentType::SubComponentType_cylinderCollider);
}
