#include <gtest/gtest.h>

#include "ScriptSystemTestFixtures.h"

#include "NewUuid.h"
#include "Replication.h"
#include "bindings/WorldBindings.h"
#include "assets/AssetRegistry.h"

#include <Protocol.h>
#include <StructuralChanges.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::addChildObject;
  using fixtures::addObject;
  using scriptSystemFixtures::ScriptSystemTest;

  // One tick's replication, with what it reported to scene scripts.
  struct Replicated {
    std::vector<net::Message> messages;
    std::vector<uuids::uuid> spawned;
    std::vector<uuids::uuid> destroyed;

    [[nodiscard]] std::vector<uuids::uuid> destroyMessages() const
    {
      std::vector<uuids::uuid> uuids;
      for (const auto& message : messages)
      {
        if (message.getType() == net::MessageType::objectDestroyed)
        {
          net::MessageReader reader(message);
          uuids.push_back(uuids::uuid::from_string(reader.readString()).value());
        }
      }

      return uuids;
    }

    void applyTo(ObjectManager& view) const
    {
      for (const auto& message : messages)
      {
        if (message.getType() == net::MessageType::objectSpawned)
        {
          replication::applyObjectSpawned(view, message);
        }
        else if (message.getType() == net::MessageType::objectDestroyed)
        {
          replication::applyObjectDestroyed(view, message);
        }
      }
    }
  };

  class WorldDestroyTest : public ScriptSystemTest {
  protected:
    WorldBindings bindings = WorldBindingsProvider::getBindings();
    std::shared_ptr<Object> tank;
    std::shared_ptr<Object> turret;
    std::shared_ptr<Object> barrel;
    std::shared_ptr<Object> sibling;

    void SetUp() override
    {
      discardBuffers();
      tank = addObject(scene, "Tank");
      turret = addChildObject(scene, "Turret", tank);
      barrel = addChildObject(scene, "Barrel", turret);
      sibling = addObject(scene, "Sibling");
      BindingContext::setObjectManager(&manager());
    }

    void TearDown() override
    {
      discardBuffers();
      BindingContext::setAssetRegistry(nullptr);
      ScriptSystemTest::TearDown();
    }

    static void discardBuffers()
    {
      [[maybe_unused]] const auto spawned = BindingContext::takeSpawned();
      [[maybe_unused]] const auto destroyed = BindingContext::takeDestroyed();
    }

    void destroy(const std::shared_ptr<Object>& object, const bool keepChildren = false) const
    {
      bindings.destroyObject(id(object).c_str(), keepChildren);
    }

    [[nodiscard]] Replicated replicate() const
    {
      Replicated result;
      replicateStructuralChanges(
        &manager(),
        &BindingContext::takeComponentEdits,
        &BindingContext::takeMoves,
        &BindingContext::takeSpawned,
        &BindingContext::takeDestroyed,
        &BindingContext::takeStructuralComponentChanges,
        [&result](const net::Message& message) { result.messages.push_back(message); },
        [&result](const std::vector<uuids::uuid>& spawned, const std::vector<uuids::uuid>& destroyed)
        {
          result.spawned = spawned;
          result.destroyed = destroyed;
        });

      return result;
    }

    [[nodiscard]] fixtures::Scene replica() const
    {
      fixtures::Scene view = fixtures::makeScene();
      view.objectManager->restoreFromJSON(manager().serialize().at("objects"));
      return view;
    }

    [[nodiscard]] static std::vector<uuids::uuid> uuidsOf(const std::vector<std::shared_ptr<Object>>& objects)
    {
      std::vector<uuids::uuid> uuids;
      for (const auto& object : objects)
      {
        uuids.push_back(object->getUUID());
      }

      return uuids;
    }

    // The server and a view that applied the same messages both hold exactly these objects.
    void expectBothHold(const fixtures::Scene& view, const Replicated& tick,
                        const std::vector<std::shared_ptr<Object>>& expected) const
    {
      tick.applyTo(*view.objectManager);

      for (const auto* side : { &manager(), view.objectManager.get() })
      {
        ASSERT_EQ(side->getAllObjects().size(), expected.size());
        for (const auto& object : expected)
        {
          EXPECT_NE(side->getObjectByUUID(object->getUUID()), nullptr) << object->getName();
        }
      }
    }
  };

  TEST_F(WorldDestroyTest, DestroysTheWholeSubtreeDeepestFirst)
  {
    const auto view = replica();

    destroy(tank);
    const auto tick = replicate();

    const auto order = uuidsOf({ barrel, turret, tank });
    EXPECT_EQ(tick.destroyMessages(), order);
    EXPECT_EQ(tick.destroyed, order);
    expectBothHold(view, tick, { sibling });
  }

  TEST_F(WorldDestroyTest, KeepChildrenMovesThemUpALevel)
  {
    const auto view = replica();

    destroy(tank, true);
    const auto tick = replicate();

    EXPECT_EQ(tick.destroyMessages(), uuidsOf({ tank }));
    expectBothHold(view, tick, { turret, barrel, sibling });
    EXPECT_EQ(turret->getParent(), nullptr);
    EXPECT_EQ(barrel->getParent(), turret);

    const auto viewTurret = view.objectManager->getObjectByUUID(turret->getUUID());
    ASSERT_NE(viewTurret, nullptr);
    EXPECT_EQ(viewTurret->getParent(), nullptr);
  }

  TEST_F(WorldDestroyTest, AChildThenItsParentBroadcastsEachOnce)
  {
    const auto view = replica();

    destroy(turret);
    destroy(tank);
    destroy(barrel);
    destroy(tank);
    const auto tick = replicate();

    EXPECT_EQ(tick.destroyMessages(), uuidsOf({ barrel, turret, tank }));
    expectBothHold(view, tick, { sibling });
  }

  TEST_F(WorldDestroyTest, AParentThenItsChildBroadcastsEachOnce)
  {
    const auto view = replica();

    destroy(tank);
    destroy(turret, true);
    destroy(barrel);
    const auto tick = replicate();

    EXPECT_EQ(tick.destroyMessages(), uuidsOf({ barrel, turret, tank }));
    expectBothHold(view, tick, { sibling });
  }

  TEST_F(WorldDestroyTest, AChildDestroyedKeepingItsChildrenThenTheParentWhole)
  {
    const auto view = replica();

    destroy(turret, true);
    destroy(tank);
    const auto tick = replicate();

    EXPECT_EQ(tick.destroyMessages(), uuidsOf({ turret, barrel, tank }));
    expectBothHold(view, tick, { sibling });
  }

  TEST_F(WorldDestroyTest, AParentDestroyedKeepingItsChildrenThenAChildWhole)
  {
    const auto view = replica();

    destroy(tank, true);
    destroy(turret);
    const auto tick = replicate();

    EXPECT_EQ(tick.destroyMessages(), uuidsOf({ tank, barrel, turret }));
    expectBothHold(view, tick, { sibling });
  }

  TEST_F(WorldDestroyTest, StopsEveryRemovedScriptWhenAChildDestroysItsAncestor)
  {
    addScript(tank, "TankScript");
    addScript(turret, "TurretScript");
    addScript(barrel, "BarrelScript");
    addScript(sibling, "SiblingScript");
    state.startHook = [this](const std::string&, const std::string& className)
    {
      if (className == "BarrelScript")
      {
        destroy(tank);
      }
    };
    manager().start();

    scriptSystem.fixedUpdate(manager(), 0.02f);
    const auto tick = replicate();
    scriptSystem.fixedUpdate(manager(), 0.02f);
    scriptSystem.fixedUpdate(manager(), 0.02f);

    EXPECT_EQ(tick.destroyed, uuidsOf({ barrel, turret, tank }));
    EXPECT_EQ(count(call("stop", tank, "TankScript")), 1);
    EXPECT_EQ(count(call("stop", turret, "TurretScript")), 1);
    EXPECT_EQ(count(call("stop", barrel, "BarrelScript")), 1);
    EXPECT_EQ(count(call("stop", sibling, "SiblingScript")), 0);
    EXPECT_EQ(count(call("fixed", sibling, "SiblingScript")), 3);
  }

  class WorldDestroySpawnedTest : public WorldDestroyTest {
  protected:
    AssetRegistry registry;
    std::string prefab;

    // A prefab of the Tank tree, spawned while a script pass holds it in the pending additions.
    [[nodiscard]] std::shared_ptr<Object> spawnTank()
    {
      const auto prefabUUID = newUuid();
      registry.registerAsset({ prefabUUID, AssetType::Prefab, "Tank", "", tank->serialize().dump(), "" });
      BindingContext::setAssetRegistry(&registry);
      manager().start();

      const std::string spawned = bindings.spawnPrefab(uuids::to_string(prefabUUID).c_str(), 0, 0, 0);
      return manager().getObjectByUUID(uuids::uuid::from_string(spawned).value());
    }
  };

  TEST_F(WorldDestroySpawnedTest, APrefabSpawnedAndDestroyedInOnePassLeavesNothing)
  {
    const auto view = replica();
    const ObjectManager::ScriptPassGuard pass(manager());

    const auto root = spawnTank();
    ASSERT_NE(root, nullptr);
    ASSERT_EQ(manager().getPendingAdditions().size(), 3u);

    destroy(root);
    const auto tick = replicate();

    EXPECT_EQ(tick.destroyMessages().size(), 3u);
    EXPECT_TRUE(tick.spawned.empty());
    EXPECT_TRUE(manager().getPendingAdditions().empty());
    expectBothHold(view, tick, { tank, turret, barrel, sibling });
  }

  TEST_F(WorldDestroySpawnedTest, ChildrenKeptFromASpawnedPrefabAreReportedAsSpawned)
  {
    const auto view = replica();
    const ObjectManager::ScriptPassGuard pass(manager());

    const auto root = spawnTank();
    ASSERT_NE(root, nullptr);
    ASSERT_EQ(root->getChildren().size(), 1u);
    const auto keptTurret = root->getChildren().front();
    ASSERT_EQ(keptTurret->getChildren().size(), 1u);
    const auto keptBarrel = keptTurret->getChildren().front();

    destroy(root, true);
    const auto tick = replicate();

    EXPECT_EQ(tick.spawned, uuidsOf({ keptTurret, keptBarrel }));
    expectBothHold(view, tick, { tank, turret, barrel, sibling, keptTurret, keptBarrel });
  }
}
