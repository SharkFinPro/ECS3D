#include <gtest/gtest.h>

#include "TestScene.h"
#include <HingeJointChoices.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>

#include <memory>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  using namespace hingeJointChoices;

  std::vector<std::string> labelsOf(const std::vector<Choice>& choices)
  {
    std::vector<std::string> labels;
    for (const auto& choice : choices)
    {
      labels.push_back(choice.label);
    }

    return labels;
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

  const auto choices = buildChoices(scene.objectManager.get(), door->getUUID());

  ASSERT_FALSE(choices.empty());
  EXPECT_EQ(choices.front().label, worldLabel);
  EXPECT_TRUE(choices.front().uuid.is_nil());
}

TEST(HingeJointChoices, NoManagerStillOffersWorld)
{
  const auto choices = buildChoices(nullptr, uuids::uuid{});

  ASSERT_EQ(choices.size(), 1u);
  EXPECT_EQ(choices.front().label, worldLabel);
}

TEST(HingeJointChoices, ListsTheOtherObjectsInTreeOrderAndLeavesOutTheOwner)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto door = fixtures::addObject(scene, "Door");
  const auto crate = fixtures::addObject(scene, "Crate");

  const auto choices = buildChoices(scene.objectManager.get(), door->getUUID());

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

  const auto choices = buildChoices(scene.objectManager.get(), door->getUUID());

  EXPECT_EQ(labelsOf(choices), (std::vector<std::string>{ worldLabel, "Frame", "Frame / Hinge", "Crate" }));
  EXPECT_TRUE(offers(choices, hinge->getUUID()));
}

TEST(HingeJointChoices, ChildOwnerIsExcludedButItsParentStays)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto leaf = fixtures::addChildObject(scene, "Leaf", frame);

  const auto choices = buildChoices(scene.objectManager.get(), leaf->getUUID());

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

  const auto choices = buildChoices(scene.objectManager.get(), owner->getUUID());

  const auto firstLabel = labelFor(choices, first->getUUID());
  const auto secondLabel = labelFor(choices, second->getUUID());
  EXPECT_NE(firstLabel, secondLabel);
  EXPECT_EQ(firstLabel, "Crate (" + uuids::to_string(first->getUUID()).substr(0, 8) + ")");
  EXPECT_EQ(secondLabel, "Crate (" + uuids::to_string(second->getUUID()).substr(0, 8) + ")");
  EXPECT_EQ(labelFor(choices, lone->getUUID()), "Barrel");
}

TEST(HingeJointChoices, LabelForNamesWorldAnObjectAndAMissingUuid)
{
  const auto scene = fixtures::makeScene();
  const auto frame = fixtures::addObject(scene, "Frame");
  const auto door = fixtures::addObject(scene, "Door");
  const auto stranger = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();

  const auto choices = buildChoices(scene.objectManager.get(), door->getUUID());

  EXPECT_EQ(labelFor(choices, uuids::uuid{}), worldLabel);
  EXPECT_EQ(labelFor(choices, frame->getUUID()), "Frame");
  EXPECT_EQ(labelFor(choices, stranger), missingLabel);
  EXPECT_EQ(labelFor(choices, door->getUUID()), missingLabel);
}
