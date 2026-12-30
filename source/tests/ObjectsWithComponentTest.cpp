#include <gtest/gtest.h>

#include "TestScene.h"
#include "ComponentRegistry.h"
#include "ParticleLifetimeSystem.h"
#include "PhysicsSystem.h"
#include "PlayerSlots.h"
#include "assets/AssetRegistry.h"
#include "objects/CameraSelection.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/ObjectOrder.h"
#include "objects/components/Camera.h"
#include "objects/components/Component.h"
#include "objects/components/ParticleEmitter.h"
#include "objects/components/PlayerController.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "terrain/TerrainStreamFocus.h"

#include <AudioListenerSelection.h>
#include <NewUuid.h>
#include <Protocol.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {
  std::vector<const Object*> sorted(std::vector<const Object*> objects)
  {
    std::ranges::sort(objects);
    return objects;
  }

  // Every list holds exactly the objects of getAllObjects() that own its type.
  void expectExact(const ObjectManager& manager)
  {
    for (int i = 0; i < static_cast<int>(ComponentType::count); ++i)
    {
      const auto type = static_cast<ComponentType>(i);

      std::vector<const Object*> expected;
      for (const auto& object : manager.getAllObjects())
      {
        if (object->getComponents().contains(type))
        {
          expected.push_back(object.get());
        }
      }

      const auto& listed = manager.getObjectsWith(type);
      EXPECT_EQ(sorted({ listed.begin(), listed.end() }), sorted(expected)) << "type " << i;
    }
  }

  [[nodiscard]] bool lists(const ObjectManager& manager, const ComponentType type,
                           const std::shared_ptr<Object>& object)
  {
    const auto& listed = manager.getObjectsWith(type);
    return std::ranges::find(listed, object.get()) != listed.end();
  }

  template<typename T>
  std::shared_ptr<T> add(const fixtures::Scene& scene, const std::shared_ptr<Object>& object, const std::string& key)
  {
    auto component = std::dynamic_pointer_cast<T>(scene.componentRegistry->create(key));
    object->addComponent(component);
    return component;
  }

  std::shared_ptr<Object> addWithUUID(const fixtures::Scene& scene, const uuids::uuid& uuid)
  {
    auto object = std::make_shared<Object>("Object", uuid);
    scene.objectManager->addObject(object);
    return object;
  }

  const uuids::uuid lowUUID = uuids::uuid::from_string("10000000-0000-4000-8000-000000000000").value();
  const uuids::uuid highUUID = uuids::uuid::from_string("20000000-0000-4000-8000-000000000000").value();
}

TEST(ObjectsWithComponent, FollowsAComponentAddedToAndRemovedFromAPlacedObject)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  const auto third = fixtures::addObject(scene, "Third");

  const auto camera = add<Camera>(scene, first, "Camera");
  add<Camera>(scene, second, "Camera");
  add<Camera>(scene, third, "Camera");
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::camera).size(), 3u);
  expectExact(*scene.objectManager);

  first->removeComponent(camera);
  EXPECT_FALSE(lists(*scene.objectManager, ComponentType::camera, first));
  EXPECT_TRUE(lists(*scene.objectManager, ComponentType::camera, third));
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, ListsAnObjectThatArrivesAndLeavesWithItsComponents)
{
  const auto scene = fixtures::makeScene();
  const auto object = std::make_shared<Object>("Ready");
  add<Camera>(scene, object, "Camera");
  EXPECT_TRUE(scene.objectManager->getObjectsWith(ComponentType::camera).empty());

  scene.objectManager->addObject(object);
  EXPECT_TRUE(lists(*scene.objectManager, ComponentType::camera, object));
  expectExact(*scene.objectManager);

  scene.objectManager->removeObject(object);
  scene.objectManager->deleteObjectsMarkedForDeletion();
  EXPECT_TRUE(scene.objectManager->getObjectsWith(ComponentType::camera).empty());

  // Off the lists, so a later component change does not bring it back.
  add<PlayerController>(scene, object, "PlayerController");
  EXPECT_TRUE(scene.objectManager->getObjectsWith(ComponentType::playerController).empty());
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, ListsAPendingAdditionOnlyOnceFlushed)
{
  const auto scene = fixtures::makeScene();
  std::shared_ptr<Object> object;
  {
    ObjectManager::ScriptPassGuard guard(*scene.objectManager);
    object = fixtures::addObject(scene, "Spawned");
    add<Camera>(scene, object, "Camera");
    EXPECT_FALSE(lists(*scene.objectManager, ComponentType::camera, object));
    expectExact(*scene.objectManager);
  }

  scene.objectManager->flushPendingAdditions();
  EXPECT_TRUE(lists(*scene.objectManager, ComponentType::camera, object));
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, FollowsASubtreeRemovedAndRestored)
{
  const auto scene = fixtures::makeScene();
  const auto root = fixtures::addObject(scene, "Root");
  const auto child = fixtures::addChildObject(scene, "Child", root);
  add<Camera>(scene, child, "Camera");
  const auto other = fixtures::addObject(scene, "Other");
  add<Camera>(scene, other, "Camera");

  const auto body = root->serialize();
  scene.objectManager->removeSubtree(root);
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::camera).size(), 1u);
  expectExact(*scene.objectManager);

  const auto restored = scene.objectManager->restoreSubtree(body, nullptr, 0);
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::camera).size(), 2u);
  EXPECT_TRUE(lists(*scene.objectManager, ComponentType::camera, restored->getChildren().front()));
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, FollowsAReloadFromJSONAndFromASnapshot)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  add<Camera>(scene, object, "Camera");

  scene.objectManager->start();
  const auto saved = scene.objectManager->serialize().at("objects");
  fixtures::addObject(scene, "Spawned");
  scene.objectManager->stop();
  scene.objectManager->restoreFromJSON(saved);
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::camera).size(), 1u);
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::transform).size(), 1u);
  expectExact(*scene.objectManager);

  net::Message message;
  scene.objectManager->pack(message);
  net::MessageReader reader(message);
  scene.objectManager->unpack(reader);
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::camera).size(), 1u);
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, DropsAComponentAnUnpackNoLongerNames)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  net::Message message;
  object->pack(message);

  add<Camera>(scene, object, "Camera");
  ASSERT_TRUE(lists(*scene.objectManager, ComponentType::camera, object));

  net::MessageReader reader(message);
  object->unpack(reader);
  EXPECT_FALSE(lists(*scene.objectManager, ComponentType::camera, object));
  EXPECT_TRUE(lists(*scene.objectManager, ComponentType::transform, object));
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, ListOrderFollowsGetAllObjectsAfterSwapRemovals)
{
  const auto scene = fixtures::makeScene();
  std::vector<std::shared_ptr<Object>> objects;
  std::vector<std::shared_ptr<RigidBody>> bodies;
  for (int i = 0; i < 5; ++i)
  {
    objects.push_back(fixtures::addObject(scene, "Body"));
    bodies.push_back(fixtures::addRigidBody(objects.back()));
  }

  objects[0]->removeComponent(bodies[0]);
  objects[0]->addComponent(bodies[0]);

  const std::vector<Object*> expected{ objects[0].get(), objects[1].get(), objects[2].get(), objects[3].get(),
                                       objects[4].get() };
  EXPECT_EQ(objectsInListOrder(*scene.objectManager, ComponentType::rigidBody), expected);
}

TEST(ObjectsWithComponent, ASwappedObjectKeepsItsPlaceForALaterRemoval)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  const auto third = fixtures::addObject(scene, "Third");

  const auto firstCamera = add<Camera>(scene, first, "Camera");
  add<Camera>(scene, second, "Camera");
  const auto thirdCamera = add<Camera>(scene, third, "Camera");

  // The third is swapped into the first's place, then removed from there.
  first->removeComponent(firstCamera);
  third->removeComponent(thirdCamera);

  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::camera), std::vector<Object*>{ second.get() });
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, AnObjectHeldAcrossAReloadStaysOffTheLists)
{
  const auto scene = fixtures::makeScene();
  const auto held = fixtures::addObject(scene, "Held");
  const auto saved = scene.objectManager->serialize().at("objects");

  scene.objectManager->restoreFromJSON(saved);
  add<Camera>(scene, held, "Camera");

  EXPECT_TRUE(scene.objectManager->getObjectsWith(ComponentType::camera).empty());
  EXPECT_EQ(scene.objectManager->getObjectsWith(ComponentType::transform).size(), 1u);
  expectExact(*scene.objectManager);
}

TEST(ObjectsWithComponent, AnObjectTakenByASecondManagerMovesToItsLists)
{
  const auto scene = fixtures::makeScene();
  const auto other = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const auto camera = add<Camera>(scene, object, "Camera");

  other.objectManager->addObject(object);
  ASSERT_FALSE(lists(*scene.objectManager, ComponentType::camera, object));
  ASSERT_FALSE(lists(*scene.objectManager, ComponentType::transform, object));
  ASSERT_TRUE(lists(*other.objectManager, ComponentType::camera, object));

  object->removeComponent(camera);
  EXPECT_TRUE(scene.objectManager->getObjectsWith(ComponentType::camera).empty());
  EXPECT_FALSE(lists(*other.objectManager, ComponentType::camera, object));
  EXPECT_TRUE(lists(*other.objectManager, ComponentType::transform, object));
}

TEST(ObjectsWithComponent, PhysicsStepsBodiesInListOrder)
{
  const auto scene = fixtures::makeScene();
  const auto blocker = fixtures::addObject(scene, "Blocker", { 3.0f, 0.0f, 0.0f });
  const auto mover = fixtures::addObject(scene, "Mover");

  std::vector<std::shared_ptr<RigidBody>> bodies;
  for (const auto& object : { blocker, mover })
  {
    fixtures::addSphereCollider(object, 0.5f);
    bodies.push_back(fixtures::addRigidBody(object));
    bodies.back()->setDoGravity(false);
  }
  bodies[0]->setVelocity({ 0.0f, 10.0f, 0.0f });
  bodies[1]->setVelocity({ 5.0f, 0.0f, 0.0f });

  // Puts the mover ahead of the blocker in the type list.
  blocker->removeComponent(bodies[0]);
  blocker->addComponent(bodies[0]);

  PhysicsSystem::fixedUpdate(*scene.objectManager, PhysicsSystem::referenceStep);

  // The blocker has left the mover's way by the time the mover's move is tested.
  fixtures::expectNear(fixtures::positionOf(blocker), { 3.0f, 10.0f, 0.0f });
  fixtures::expectNear(fixtures::positionOf(mover), { 5.0f, 0.0f, 0.0f });
}

// Each selection below adds the losing object's component first, so the type list starts with it.
TEST(ObjectsWithComponent, ActiveCameraIsTheFirstInTreeOrder)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  const auto child = fixtures::addChildObject(scene, "Child", first);

  add<Camera>(scene, second, "Camera");
  add<Camera>(scene, child, "Camera");

  EXPECT_EQ(findActiveCamera(*scene.objectManager, std::nullopt), child);
  EXPECT_EQ(findActiveCamera(*scene.objectManager, second->getUUID()), second);
}

TEST(ObjectsWithComponent, ActiveCameraSeesAPendingChildAsTheTreeDoes)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  add<Camera>(scene, second, "Camera");

  ObjectManager::ScriptPassGuard guard(*scene.objectManager);
  const auto child = fixtures::addChildObject(scene, "Child", first);
  add<Camera>(scene, child, "Camera");

  EXPECT_EQ(findActiveCamera(*scene.objectManager, std::nullopt), child);
}

TEST(ObjectsWithComponent, PlayerCameraIsTheFirstInTreeOrder)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  const auto child = fixtures::addChildObject(scene, "Child", first);

  for (const auto& object : { second, child })
  {
    add<Camera>(scene, object, "Camera");
    add<PlayerController>(scene, object, "PlayerController")->setPlayerSlot(2);
  }

  EXPECT_EQ(findPlayerCamera(*scene.objectManager, 2), child->getUUID());
  EXPECT_EQ(findPlayerCamera(*scene.objectManager, 1), std::nullopt);
  EXPECT_EQ(playerSlotsInScene(*scene.objectManager), std::vector<int32_t>{ 2 });
}

TEST(ObjectsWithComponent, AudioListenerIsTheFirstInTreeOrder)
{
  const auto scene = fixtures::makeScene();
  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  const auto child = fixtures::addChildObject(scene, "Child", first);
  fixtures::transformOf(child)->setPosition({ 1.0f, 0.0f, 0.0f });
  fixtures::transformOf(second)->setPosition({ 2.0f, 0.0f, 0.0f });

  add<Component>(scene, second, "AudioListener");
  add<Component>(scene, child, "AudioListener");

  const auto unowned = chooseAudioListener(*scene.objectManager, 0, std::nullopt);
  ASSERT_TRUE(unowned.has_value());
  EXPECT_EQ(unowned->position.x, 1.0f);

  add<PlayerController>(scene, first, "PlayerController")->setPlayerSlot(1);
  add<PlayerController>(scene, second, "PlayerController")->setPlayerSlot(0);
  const auto own = chooseAudioListener(*scene.objectManager, 0, std::nullopt);
  ASSERT_TRUE(own.has_value());
  EXPECT_EQ(own->position.x, 2.0f);

  const auto inherited = chooseAudioListener(*scene.objectManager, 1, std::nullopt);
  ASSERT_TRUE(inherited.has_value());
  EXPECT_EQ(inherited->position.x, 1.0f);
}

TEST(ObjectsWithComponent, TerrainFocusTakesTheLowestUuidThenTheFirstListed)
{
  for (const bool repeated : { false, true })
  {
    const auto scene = fixtures::makeScene();
    const auto first = addWithUUID(scene, repeated ? lowUUID : highUUID);
    const auto second = addWithUUID(scene, lowUUID);
    fixtures::transformOf(first)->setPosition({ 10.0f, 0.0f, 0.0f });
    fixtures::transformOf(second)->setPosition({ 20.0f, 0.0f, 0.0f });

    add<Component>(scene, second, "Terrain");
    add<Component>(scene, first, "Terrain");

    const auto focus = terrain::streamFocus(*scene.objectManager, {}, glm::vec3(0.0f), 1.0f);
    EXPECT_EQ(focus.x, repeated ? -10.0f : -20.0f);
  }
}

TEST(ObjectsWithComponent, PlayerPositionTakesTheLowestUuidThenTheFirstListed)
{
  for (const bool repeated : { false, true })
  {
    const auto scene = fixtures::makeScene();
    const auto first = addWithUUID(scene, repeated ? lowUUID : highUUID);
    const auto second = addWithUUID(scene, lowUUID);
    fixtures::transformOf(first)->setPosition({ 10.0f, 0.0f, 0.0f });
    fixtures::transformOf(second)->setPosition({ 20.0f, 0.0f, 0.0f });

    add<PlayerController>(scene, second, "PlayerController")->setPlayerSlot(0);
    add<PlayerController>(scene, first, "PlayerController")->setPlayerSlot(0);

    const auto position = terrain::playerPosition(*scene.objectManager, 0);
    ASSERT_TRUE(position.has_value());
    EXPECT_EQ(position->x, repeated ? 10.0f : 20.0f);
  }
}

TEST(ObjectsWithComponent, FinishedEffectsAreReportedInListOrder)
{
  const auto scene = fixtures::makeScene();
  AssetRegistry registry;
  const auto effect = newUuid();
  registry.registerAsset({ .uuid = effect, .type = AssetType::ParticleEffect, .path = "OneShot",
                           .body = R"({"version":1,"layers":[{"name":"Burst","duration":1.0,"looping":false,)"
                                   R"("lifetime":{"min":0.5,"max":0.5}}]})" });

  const auto first = fixtures::addObject(scene, "First");
  const auto second = fixtures::addObject(scene, "Second");
  for (const auto& object : { second, first })
  {
    const auto emitter = add<ParticleEmitter>(scene, object, "ParticleEmitter");
    emitter->setEffect(effect);
    emitter->setDestroyWhenFinished(true);
  }
  scene.objectManager->start();

  ParticleLifetimeSystem particles;
  std::vector<uuids::uuid> destroyed;
  for (int tick = 0; tick < 150 && destroyed.empty(); ++tick)
  {
    destroyed = particles.fixedUpdate(*scene.objectManager, registry, 1.0f / 60.0f);
  }

  EXPECT_EQ(destroyed, (std::vector<uuids::uuid>{ first->getUUID(), second->getUUID() }));
}
