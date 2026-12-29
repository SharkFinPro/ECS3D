#include "ScriptSystemTestFixtures.h"

#include "objects/components/Script.h"

#include <nlohmann/json.hpp>
#include <memory>
#include <string>

// The sweep skips a scene whose structure revision has not moved, so every test here sweeps a quiet scene
// first and then makes one change that has to be noticed.
namespace {
  using namespace scriptSystemFixtures;

  constexpr float step = 0.02f;

  class ScriptSystemOrphanSweepTest : public ScriptSystemTest {
  protected:
    std::shared_ptr<Object> object;
    std::shared_ptr<Script> mover;

    void SetUp() override
    {
      object = addScriptedObject("A", {});
      mover = addScript(object, "Mover");
      manager().start();
      scriptSystem.start(manager());
      tick();
      tick();
      ASSERT_EQ(count(call("detach", object, "Mover")), 0);
    }

    void tick()
    {
      scriptSystem.fixedUpdate(manager(), step);
    }

    void expectStoppedAndDetached(const std::shared_ptr<Object>& owner, const char* className) const
    {
      EXPECT_EQ(count(call("stop", owner, className)), 1);
      EXPECT_EQ(count(call("detach", owner, className)), 1);
    }
  };
}

TEST_F(ScriptSystemOrphanSweepTest, ARemovedScriptIsDetached)
{
  object->removeComponent(mover);
  tick();

  expectStoppedAndDetached(object, "Mover");
}

TEST_F(ScriptSystemOrphanSweepTest, AReplacementOfTheSameClassGetsItsOwnInstance)
{
  object->removeComponent(mover);
  addScript(object, "Mover");
  tick();

  expectStoppedAndDetached(object, "Mover");
  EXPECT_EQ(count(call("attach", object, "Mover")), 2);
}

TEST_F(ScriptSystemOrphanSweepTest, ARenamedScriptGivesUpItsInstance)
{
  mover->setClassName("Spinner");
  tick();

  expectStoppedAndDetached(object, "Mover");
  EXPECT_EQ(count(call("attach", object, "Spinner")), 1);
}

TEST_F(ScriptSystemOrphanSweepTest, ARenameThroughLoadedDataIsNoticed)
{
  mover->loadFromJSON({ { "className", "Spinner" } });
  tick();

  expectStoppedAndDetached(object, "Mover");
}

TEST_F(ScriptSystemOrphanSweepTest, ADestroyedObjectIsDetached)
{
  manager().removeObject(object);
  manager().deleteObjectsMarkedForDeletion();
  tick();

  expectStoppedAndDetached(object, "Mover");
}

TEST_F(ScriptSystemOrphanSweepTest, StoppingDetachesEverything)
{
  scriptSystem.stop(manager());

  expectStoppedAndDetached(object, "Mover");
}

TEST_F(ScriptSystemOrphanSweepTest, ARebuiltSceneGetsFreshInstances)
{
  manager().restoreFromJSON(manager().serialize().at("objects"));
  tick();

  expectStoppedAndDetached(object, "Mover");
  EXPECT_EQ(count(call("attach", object, "Mover")), 2);
}

TEST_F(ScriptSystemOrphanSweepTest, AnUndoneDeletionGetsAFreshInstance)
{
  const auto body = object->serialize();
  manager().removeSubtree(object);
  const auto restored = manager().restoreSubtree(body, nullptr, 0);
  tick();

  expectStoppedAndDetached(object, "Mover");
  EXPECT_EQ(count(call("attach", restored, "Mover")), 2);
}

TEST_F(ScriptSystemOrphanSweepTest, SwitchingToAnotherSceneDetachesTheLeftOnes)
{
  const auto other = fixtures::makeScene();
  scriptSystem.fixedUpdate(*other.objectManager, step);

  expectStoppedAndDetached(object, "Mover");
}

TEST_F(ScriptSystemOrphanSweepTest, ARemovalMadeByAStopDuringTheSweepIsSweptNextTime)
{
  const auto second = addScriptedObject("B", { "Second" });
  tick();
  state.stopHook = [&](const std::string&, const std::string& className)
  {
    if (className == "Mover")
    {
      second->removeComponent(second->getScripts().front());
    }
  };
  object->removeComponent(mover);

  tick();
  tick();

  expectStoppedAndDetached(second, "Second");
}

TEST_F(ScriptSystemOrphanSweepTest, TheRevisionMovesForScriptChangesAndNotForTheirFields)
{
  auto before = ObjectManager::structureRevision();
  mover->loadFromJSON({ { "className", "Mover" }, { "fields", nlohmann::json::array() } });
  mover->setClassName("Mover");
  EXPECT_EQ(ObjectManager::structureRevision(), before);

  const auto added = addScript(object, "Spinner");
  EXPECT_NE(ObjectManager::structureRevision(), before);

  before = ObjectManager::structureRevision();
  object->removeComponent(added);
  EXPECT_NE(ObjectManager::structureRevision(), before);

  before = ObjectManager::structureRevision();
  const auto other = fixtures::makeScene();
  EXPECT_NE(ObjectManager::structureRevision(), before);
}
