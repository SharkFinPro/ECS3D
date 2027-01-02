#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Animator.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneCarry.h"
#include "scenes/SceneManager.h"

#include <glm/vec3.hpp>
#include <memory>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::expectNear;
  using fixtures::positionOf;
  using fixtures::transformOf;

  const auto fromUUID = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();
  const auto toUUID = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value();
  const auto sharedUUID = uuids::uuid::from_string("33333333-3333-3333-3333-333333333333").value();
  const auto otherUUID = uuids::uuid::from_string("44444444-4444-4444-4444-444444444444").value();

  class SceneCarryTest : public ::testing::Test {
  protected:
    std::shared_ptr<ComponentRegistry> registry = std::make_shared<ComponentRegistry>();
    std::shared_ptr<SceneAsset> from;
    std::shared_ptr<SceneAsset> to;

    void SetUp() override
    {
      registerDataComponents(*registry);
      from = std::make_shared<SceneAsset>(fromUUID, "From", registry);
      to = std::make_shared<SceneAsset>(toUUID, "To", registry);
    }

    static std::shared_ptr<Object> add(const SceneAsset& scene, const std::string& name, const glm::vec3& position,
                                       const std::shared_ptr<Object>& parent = nullptr,
                                       const uuids::uuid& uuid = {})
    {
      // An Object comes with its Transform, and draws its own uuid unless given one.
      const auto object = uuid.is_nil() ? std::make_shared<Object>(name) : std::make_shared<Object>(name, uuid);
      object->setParent(parent);
      scene.getObjectManager()->addObject(object);
      transformOf(object)->setPosition(position);

      return object;
    }

    // Both scenes running, as they are when a script changes scenes.
    void startBoth() const
    {
      from->start();
      to->start();
    }

    std::vector<std::shared_ptr<Object>> carry(const std::vector<uuids::uuid>& uuids) const
    {
      auto carried = takeCarriedObjects(*from->getObjectManager(), uuids);
      placeCarriedObjects(*to->getObjectManager(), carried);
      return carried;
    }
  };
}

TEST_F(SceneCarryTest, KeepsTheSameObjectAndItsLiveValues)
{
  const auto object = add(*from, "Traveler", { 1, 0, 0 });
  const auto body = std::make_shared<RigidBody>();
  object->addComponent(body);
  startBoth();
  transformOf(object)->setPosition({ 7, 8, 9 });
  body->setVelocity({ 0, 3, 0 });

  carry({ object->getUUID() });

  const auto& objects = *to->getObjectManager();
  ASSERT_EQ(objects.getObjectByUUID(object->getUUID()), object);
  EXPECT_EQ(object->getManager(), &objects);
  EXPECT_EQ(objects.getObjects().size(), 1U);
  EXPECT_EQ(objects.getAllObjects().size(), 1U);
  EXPECT_EQ(objects.findObjectByName("Traveler"), object);
  EXPECT_EQ(object->getComponent<RigidBody>(ComponentType::rigidBody), body);
  expectNear(positionOf(object), { 7, 8, 9 });
  expectNear(body->getVelocity(), { 0, 3, 0 });
  EXPECT_EQ(from->getObjectManager()->getObjectByUUID(object->getUUID()), nullptr);
  EXPECT_TRUE(from->getObjectManager()->getAllObjects().empty());
}

TEST_F(SceneCarryTest, CarriedAnimatorsHaveNoTimeLeftToSend)
{
  const auto parent = add(*from, "Parent", { 0, 0, 0 });
  const auto child = add(*from, "Child", { 0, 0, 0 }, parent);
  const auto parentAnimator = std::make_shared<Animator>();
  const auto childAnimator = std::make_shared<Animator>();
  parent->addComponent(parentAnimator);
  child->addComponent(childAnimator);
  startBoth();

  for (const auto& animator : { parentAnimator, childAnimator })
  {
    animator->play(uuids::uuid{}, 0.3f, 0.0f, 10);
    animator->setSpeed(2.0f, 11, 0.02f, 1.0f);
    ASSERT_EQ(animator->getState().blendSeconds, 0.3f);
  }

  carry({ parent->getUUID() });

  for (const auto& animator : { parentAnimator, childAnimator })
  {
    animator->setSpeed(1.0f, 12, 0.02f, 1.0f);
    EXPECT_EQ(animator->getState().blendSeconds, 0.0f);
  }
}

TEST_F(SceneCarryTest, ChildrenTravelAndAChildKeepsItsWorldPlace)
{
  const auto parent = add(*from, "Parent", { 10, 0, 0 });
  const auto child = add(*from, "Child", { 1, 0, 0 }, parent);
  const auto grandchild = add(*from, "Grandchild", { 0, 1, 0 }, child);
  startBoth();

  carry({ child->getUUID() });

  const auto& objects = *to->getObjectManager();
  EXPECT_EQ(child->getParent(), nullptr);
  EXPECT_EQ(objects.getObjects(), std::vector{ child });
  EXPECT_EQ(objects.getObjectByUUID(grandchild->getUUID()), grandchild);
  EXPECT_EQ(child->getChildren(), std::vector{ grandchild });
  expectNear(positionOf(child), { 11, 0, 0 });
  EXPECT_TRUE(parent->getChildren().empty());
  EXPECT_EQ(from->getObjectManager()->getAllObjects(), std::vector{ parent });
}

TEST_F(SceneCarryTest, ReplacesWhatHoldsTheUuidOfAnyCarriedObject)
{
  const auto traveler = add(*from, "Traveler", { 1, 0, 0 });
  const auto pet = add(*from, "Pet", { 0, 0, 0 }, traveler, sharedUUID);
  const auto holder = add(*to, "Holder", { 0, 0, 0 });
  const auto stale = add(*to, "Stale pet", { 0, 0, 0 }, holder, sharedUUID);
  add(*to, "Stale child", { 0, 0, 0 }, stale, otherUUID);
  startBoth();

  carry({ traveler->getUUID() });

  const auto& objects = *to->getObjectManager();
  EXPECT_EQ(objects.getObjectByUUID(sharedUUID), pet);
  EXPECT_EQ(objects.getObjectByUUID(otherUUID), nullptr);
  EXPECT_TRUE(holder->getChildren().empty());
  EXPECT_EQ(objects.getAllObjects().size(), 3U);
}

TEST_F(SceneCarryTest, AListedObjectBelowAnotherTravelsWithIt)
{
  const auto parent = add(*from, "Parent", { 10, 0, 0 });
  const auto child = add(*from, "Child", { 1, 0, 0 }, parent);
  const auto grandchild = add(*from, "Grandchild", { 0, 0, 0 }, child);
  startBoth();

  const auto carried = carry({ grandchild->getUUID(), parent->getUUID(), child->getUUID(), parent->getUUID() });

  EXPECT_EQ(carried, std::vector{ parent });
  EXPECT_EQ(child->getParent(), parent);
  EXPECT_EQ(grandchild->getParent(), child);
  EXPECT_EQ(to->getObjectManager()->getObjects(), std::vector{ parent });
  EXPECT_EQ(to->getObjectManager()->getAllObjects().size(), 3U);
}

TEST_F(SceneCarryTest, SkipsUnknownAndDoomedObjects)
{
  const auto doomed = add(*from, "Doomed", { 0, 0, 0 });
  const auto kept = add(*from, "Kept", { 0, 0, 0 });
  startBoth();
  from->getObjectManager()->removeObject(doomed);

  const auto carried = carry({ doomed->getUUID(), otherUUID, kept->getUUID() });

  EXPECT_EQ(carried, std::vector{ kept });
  EXPECT_EQ(from->getObjectManager()->getObjectByUUID(doomed->getUUID()), nullptr);
  EXPECT_EQ(to->getObjectManager()->getObjectByUUID(doomed->getUUID()), nullptr);
}

TEST_F(SceneCarryTest, ADoomedDescendantStaysAndItsChildMovesUp)
{
  const auto parent = add(*from, "Parent", { 10, 0, 0 });
  const auto child = add(*from, "Child", { 1, 0, 0 }, parent);
  const auto grandchild = add(*from, "Grandchild", { 0, 1, 0 }, child);
  startBoth();
  from->getObjectManager()->removeObject(child);

  EXPECT_EQ(subtreeUUIDs(*from->getObjectManager(), { parent->getUUID() }),
            (std::unordered_set{ parent->getUUID(), grandchild->getUUID() }));

  carry({ parent->getUUID() });

  EXPECT_EQ(to->getObjectManager()->getObjectByUUID(child->getUUID()), nullptr);
  EXPECT_EQ(grandchild->getParent(), parent);
  EXPECT_EQ(to->getObjectManager()->getAllObjects().size(), 2U);
  expectNear(positionOf(grandchild), { 11, 1, 0 });
}

TEST_F(SceneCarryTest, TakesAnObjectStillWaitingToBeAdded)
{
  startBoth();
  std::shared_ptr<Object> spawned;
  {
    const ObjectManager::ScriptPassGuard guard(*from->getObjectManager());
    spawned = add(*from, "Spawned", { 2, 0, 0 });
  }

  carry({ spawned->getUUID() });

  EXPECT_EQ(to->getObjectManager()->getObjectByUUID(spawned->getUUID()), spawned);
  EXPECT_TRUE(from->getObjectManager()->getPendingAdditions().empty());
  EXPECT_TRUE(from->getObjectManager()->getAllObjects().empty());
}

TEST_F(SceneCarryTest, SubtreeUuidsCoverEveryDescendantOfTheRootsThatExist)
{
  const auto parent = add(*from, "Parent", { 0, 0, 0 });
  const auto child = add(*from, "Child", { 0, 0, 0 }, parent);
  add(*from, "Bystander", { 0, 0, 0 });

  const auto uuids = subtreeUUIDs(*from->getObjectManager(), { parent->getUUID(), otherUUID });

  EXPECT_EQ(uuids, (std::unordered_set{ parent->getUUID(), child->getUUID() }));
}

TEST_F(SceneCarryTest, StopGivesBothScenesTheirAuthoredObjects)
{
  const auto traveler = add(*from, "Traveler", { 1, 0, 0 });
  const auto authored = add(*to, "Authored", { 5, 0, 0 });
  startBoth();
  transformOf(traveler)->setPosition({ 7, 0, 0 });

  carry({ traveler->getUUID() });
  from->stop();
  to->stop();

  const auto copy = from->getObjectManager()->getObjectByUUID(traveler->getUUID());
  ASSERT_NE(copy, nullptr);
  EXPECT_NE(copy, traveler);
  expectNear(positionOf(copy), { 1, 0, 0 });
  EXPECT_EQ(to->getObjectManager()->getObjectByUUID(traveler->getUUID()), nullptr);
  EXPECT_NE(to->getObjectManager()->getObjectByUUID(authored->getUUID()), nullptr);
}

TEST_F(SceneCarryTest, ASceneIsFoundByItsName)
{
  SceneManager scenes;
  scenes.addScene(from);
  scenes.addScene(to);

  EXPECT_EQ(scenes.findSceneByName("To"), to);
  EXPECT_EQ(scenes.findSceneByName("to"), nullptr);
}
