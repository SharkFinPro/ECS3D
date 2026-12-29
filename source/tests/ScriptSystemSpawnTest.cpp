#include "ScriptSystemTestFixtures.h"

#include "NewUuid.h"
#include "ScriptTimes.h"
#include "assets/AssetRegistry.h"
#include "bindings/WorldBindings.h"
#include "scenes/SceneAsset.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <vector>
#include <uuid.h>

namespace {
  using namespace scriptSystemFixtures;

  class ScriptSystemSpawnTest : public ScriptSystemTest {
  protected:
    WorldBindings bindings = WorldBindingsProvider::getBindings();
    AssetRegistry registry;
    std::shared_ptr<Object> spawner;
    uuids::uuid prefab;
    std::filesystem::path scriptsDir = makeDir();
    ScriptSystem system{ factory(), scriptsDir };

    // The root and child uuids of the last spawn() call, and what was recorded by the time it returned.
    std::string rootId;
    std::string childId;
    std::vector<std::string> callsOnReturn;

    void SetUp() override
    {
      spawner = addScriptedObject("Spawner", { "Spawner" });
      state.exposedByClass["Spawned"] = R"([{"name":"speed","type":"float"}])";
      registerPrefab("Spawned", "Spawned");
      BindingContext::setAssetRegistry(&registry);
      manager().start();
    }

    void TearDown() override
    {
      (void)BindingContext::takeSpawned();
      (void)BindingContext::takeDestroyed();
      BindingContext::setAssetRegistry(nullptr);
      std::error_code ec;
      std::filesystem::remove_all(scriptsDir, ec);
      ScriptSystemTest::TearDown();
    }

    static std::filesystem::path makeDir()
    {
      const auto directory = std::filesystem::temp_directory_path() / ("ecs3d_spawn_" + uuids::to_string(newUuid()));
      std::filesystem::create_directories(directory);

      return directory;
    }

    void registerPrefab(const char* rootClass, const char* childClass)
    {
      auto source = fixtures::makeScene();
      const auto root = fixtures::addObject(source, "Spawned Root");
      const auto child = fixtures::addChildObject(source, "Spawned Child", root);
      addScript(root, rootClass, nlohmann::json::array({ { { "name", "speed" }, { "type", "float" },
                                                           { "value", 2.0f } } }));
      addScript(child, childClass);

      prefab = newUuid();
      registry.registerAsset({ prefab, AssetType::Prefab, rootClass, "", root->serialize().dump(), "" });
    }

    void spawn()
    {
      rootId = bindings.spawnPrefab(uuids::to_string(prefab).c_str(), 0.0f, 0.0f, 0.0f);
      const auto root =
        BindingContext::getObjectManager()->getObjectByUUID(uuids::uuid::from_string(rootId).value());
      childId = uuids::to_string(root->getChildren().front()->getUUID());
      callsOnReturn = state.calls;
    }

    // Runs spawn() the first time the Spawner reaches `verb`.
    std::function<void(const std::string&, const std::string&)> spawnOnce()
    {
      return [this](const std::string&, const std::string& className)
      {
        if (className == "Spawner" && rootId.empty())
        {
          spawn();
        }
      };
    }

    // What the server does between ticks.
    void endTick()
    {
      (void)BindingContext::takeSpawned();
      manager().flushPendingAdditions();
      manager().deleteObjectsMarkedForDeletion();
    }

    void tick()
    {
      system.variableUpdate(manager());
      system.fixedUpdate(manager(), 0.02f);
      endTick();
    }

    [[nodiscard]] std::ptrdiff_t countOnReturn(const std::string& entry) const
    {
      return std::ranges::count(callsOnReturn, entry);
    }

    [[nodiscard]] static std::string spawned(const char* verb, const std::string& uuid)
    {
      return describe(verb, uuid.c_str(), "Spawned");
    }

    // Both spawned scripts have instances when spawnPrefab returns, and neither has started.
    void expectAttachedButNotStarted() const
    {
      for (const auto& uuid : { rootId, childId })
      {
        EXPECT_EQ(countOnReturn(spawned("attach", uuid)), 1);
        EXPECT_EQ(countOnReturn(spawned("start", uuid)), 0);
      }
    }

    void expectStartedOnce() const
    {
      for (const auto& uuid : { rootId, childId })
      {
        EXPECT_EQ(count(spawned("attach", uuid)), 1);
        EXPECT_EQ(count(spawned("start", uuid)), 1);
        EXPECT_LT(indexOf(spawned("start", uuid)), indexOf(spawned("fixed", uuid)));
      }
    }
  };

  TEST_F(ScriptSystemSpawnTest, ASpawnFromFixedUpdateHasItsScriptsOnReturnAndStartsThemOnTheNextPass)
  {
    state.fixedHook = spawnOnce();

    tick();

    ASSERT_FALSE(rootId.empty());
    expectAttachedButNotStarted();
    EXPECT_EQ(countOnReturn("setFloat|speed"), 1);
    EXPECT_EQ(count(spawned("start", rootId)), 0);

    // What the spawner writes afterwards must not be replaced by the saved fields.
    state.floats["speed"] = 9.0f;

    tick();
    tick();

    expectStartedOnce();
    EXPECT_EQ(count("setFloat|speed"), 1);
    EXPECT_FLOAT_EQ(state.floats["speed"], 9.0f);
  }

  TEST_F(ScriptSystemSpawnTest, ASpawnFromStartHasItsScriptsOnReturnAndStartsThemOnTheNextPass)
  {
    state.startHook = spawnOnce();

    system.start(manager());

    ASSERT_FALSE(rootId.empty());
    expectAttachedButNotStarted();
    EXPECT_EQ(count(spawned("start", rootId)), 0);

    endTick();
    tick();

    expectStartedOnce();
  }

  TEST_F(ScriptSystemSpawnTest, ASpawnFromASceneEventHasItsScriptsOnReturnUnlessTheSceneIsUnloading)
  {
    const auto level = std::make_shared<SceneAsset>(newUuid(), "Level", scene.componentRegistry);
    level->addScript(std::make_shared<Script>("Director"));
    level->getObjectManager()->start();
    system.start(*level);
    BindingContext::setObjectManager(level->getObjectManager().get());

    state.sceneEventHook = [this](const SceneEventCall&)
    {
      rootId = bindings.spawnPrefab(uuids::to_string(prefab).c_str(), 0.0f, 0.0f, 0.0f);
    };

    system.dispatchSceneEvent(*level, SceneEvent::playerJoined, nullptr, 0);

    EXPECT_EQ(count(spawned("attach", rootId)), 1);

    system.dispatchSceneEvent(*level, SceneEvent::unloading);

    EXPECT_EQ(count(spawned("attach", rootId)), 0);
  }

  TEST_F(ScriptSystemSpawnTest, ASpawnedScriptIsTickedByItsNeedsAndASkippedOneIsNotTimed)
  {
    const auto times = std::make_shared<ScriptTimes>();
    times->setEnabled(true);
    system.useTimes(times);
    registerPrefab("Idle", "Spawned");
    state.needsByClass["Spawned"] = { TickNeed::fixedUpdate };
    state.needsByClass["Idle"] = {};
    state.fixedHook = spawnOnce();
    system.start(manager());

    tick();
    ASSERT_FALSE(rootId.empty());
    tick();
    ScriptTimesCursor cursor;
    times->advance(cursor);
    tick();

    EXPECT_EQ(count(spawned("fixed", childId)), 2);
    EXPECT_EQ(count(spawned("variable", childId)), 0);
    EXPECT_EQ(count(describe("start", rootId.c_str(), "Idle")), 1);
    EXPECT_EQ(count(describe("fixed", rootId.c_str(), "Idle")), 0);
    std::vector<std::string> timed;
    for (const auto& time : times->since(cursor, 100))
    {
      timed.push_back(time.name);
    }
    EXPECT_EQ(std::ranges::count(timed, "Spawned"), 1);
    EXPECT_EQ(std::ranges::count(timed, "Idle"), 0);
  }

  TEST_F(ScriptSystemSpawnTest, ConstructorsThatKeepSpawningStopAtABoundAndCarryOnNextTick)
  {
    registerPrefab("Recursive", "Spawned");
    int constructed = 0;
    state.fixedHook = spawnOnce();
    state.attachHook = [this, &constructed](const std::string&, const std::string& className)
    {
      // Capped so a missing bound fails the count rather than overflowing the stack.
      if (className == "Recursive" && ++constructed < 20)
      {
        (void)bindings.spawnPrefab(uuids::to_string(prefab).c_str(), 0.0f, 0.0f, 0.0f);
      }
    };

    system.fixedUpdate(manager(), 0.02f);

    EXPECT_EQ(constructed, 8);

    endTick();
    system.fixedUpdate(manager(), 0.02f);

    EXPECT_GT(constructed, 8);
  }

  TEST_F(ScriptSystemSpawnTest, AnObjectSpawnedAndDestroyedInOnePassIsDetachedWithoutStarting)
  {
    state.fixedHook = [this](const std::string&, const std::string& className)
    {
      if (className == "Spawner" && rootId.empty())
      {
        spawn();
        bindings.destroyObject(rootId.c_str(), false);
      }
    };

    tick();
    tick();

    for (const auto& uuid : { rootId, childId })
    {
      EXPECT_EQ(count(spawned("attach", uuid)), 1);
      EXPECT_EQ(count(spawned("detach", uuid)), 1);
      EXPECT_EQ(count(spawned("start", uuid)), 0);
      EXPECT_EQ(count(spawned("stop", uuid)), 0);
    }
  }

  TEST_F(ScriptSystemSpawnTest, AReloadBeforeTheObjectJoinsKeepsWhatTheSpawnerSet)
  {
    state.startHook = spawnOnce();
    system.start(manager());
    state.startHook = nullptr;
    state.floats["speed"] = 9.0f;

    { std::ofstream(scriptsDir / "Changed.cs") << "// changed"; }
    system.fixedUpdate(manager(), 0.6f);

    ASSERT_EQ(count("reload"), 1);
    state.floats["speed"] = 0.0f;
    endTick();
    tick();

    EXPECT_EQ(count(spawned("attach", rootId)), 2);
    EXPECT_EQ(count(spawned("start", rootId)), 1);
    EXPECT_FLOAT_EQ(state.floats["speed"], 9.0f);
  }

  TEST_F(ScriptSystemSpawnTest, TheOrphanSweepKeepsTheInstancesOfAnObjectThatHasNotJoinedYet)
  {
    state.startHook = spawnOnce();
    system.start(manager());

    system.fixedUpdate(manager(), 0.02f);

    for (const auto& uuid : { rootId, childId })
    {
      EXPECT_EQ(count(spawned("attach", uuid)), 1);
      EXPECT_EQ(count(spawned("detach", uuid)), 0);
    }
  }

  TEST_F(ScriptSystemSpawnTest, AScriptRemovedFromAnObjectThatHasNotJoinedYetIsDetached)
  {
    state.startHook = spawnOnce();
    system.start(manager());
    system.fixedUpdate(manager(), 0.02f);
    const auto root = manager().getObjectByUUID(uuids::uuid::from_string(rootId).value());
    ASSERT_EQ(count(spawned("detach", rootId)), 0);

    root->removeComponent(root->getScripts().front());
    system.fixedUpdate(manager(), 0.02f);

    EXPECT_EQ(count(spawned("detach", rootId)), 1);
    EXPECT_EQ(count(spawned("detach", childId)), 0);
  }

  TEST_F(ScriptSystemSpawnTest, AStopRunByAttachAllCanReachTheScriptsItSpawns)
  {
    const auto leaving = addScriptedObject("Leaving", { "Leaving" });
    system.start(manager());
    state.stopHook = [this](const std::string&, const std::string& className)
    {
      if (className == "Leaving")
      {
        spawn();
      }
    };
    manager().removeObject(leaving);
    manager().deleteObjectsMarkedForDeletion();

    system.attachAll(manager());

    ASSERT_FALSE(rootId.empty());
    expectAttachedButNotStarted();
  }

  TEST_F(ScriptSystemSpawnTest, AStopRunBySceneAttachAllCanReachTheScriptsItSpawns)
  {
    const auto level = std::make_shared<SceneAsset>(newUuid(), "Level", scene.componentRegistry);
    level->addScript(std::make_shared<Script>("Director"));
    const auto leaving = std::make_shared<Object>("Leaving");
    level->getObjectManager()->addObject(leaving);
    addScript(leaving, "Leaving");
    level->getObjectManager()->start();
    system.start(*level);
    state.stopHook = [this](const std::string&, const std::string& className)
    {
      if (className == "Leaving")
      {
        spawn();
      }
    };
    level->getObjectManager()->removeObject(leaving);
    level->getObjectManager()->deleteObjectsMarkedForDeletion();

    system.attachAll(*level);

    ASSERT_FALSE(rootId.empty());
    expectAttachedButNotStarted();
  }

  TEST_F(ScriptSystemSpawnTest, StoppingBeforeTheObjectJoinsDetachesItsScriptsWithoutStoppingThem)
  {
    state.startHook = spawnOnce();
    system.start(manager());

    system.stop(manager());

    EXPECT_EQ(count(call("stop", spawner, "Spawner")), 1);
    for (const auto& uuid : { rootId, childId })
    {
      EXPECT_EQ(count(spawned("stop", uuid)), 0);
      EXPECT_EQ(count(spawned("detach", uuid)), 1);
    }
  }

  TEST_F(ScriptSystemSpawnTest, ASpawnedSubtreeIsFoundByNameAtOnce)
  {
    std::string foundChild;
    state.fixedHook = [this, &foundChild](const std::string&, const std::string& className)
    {
      if (className == "Spawner" && rootId.empty())
      {
        spawn();
        foundChild = bindings.findObjectByName("Spawned Child");
      }
    };

    system.fixedUpdate(manager(), 0.02f);

    ASSERT_FALSE(childId.empty());
    EXPECT_EQ(foundChild, childId);
    EXPECT_EQ(countOnReturn(spawned("attach", childId)), 1);
  }
}
