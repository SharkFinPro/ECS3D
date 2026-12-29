#include "ScriptSystemTestFixtures.h"

#include "bindings/ScriptFaultBindings.h"
#include "scenes/SceneAsset.h"

#include <string>
#include <vector>

namespace {
  using namespace scriptSystemFixtures;

  void report(const std::string& uuid, const std::string& className, const char* message = "Exception: boom")
  {
    ScriptFaultBindingsProvider::getBindings().report(uuid.c_str(), className.c_str(), "fixedUpdate", message);
  }

  class ScriptSystemFaultsTest : public ScriptSystemTest {
  protected:
    std::shared_ptr<SceneAsset> mainScene = std::make_shared<SceneAsset>(
      uuids::uuid::from_string("77777777-7777-7777-7777-777777777777").value(), "Main", scene.componentRegistry);

    // A running object with one script that has reported a fault.
    std::shared_ptr<Object> addFaulted(const std::string& name)
    {
      const auto object = addScriptedObject(name, { "Mover" });
      scriptSystem.start(manager());
      report(id(object), "Mover");

      return object;
    }
  };
}

TEST_F(ScriptSystemFaultsTest, AReportedFaultIsHeldOncePerScript)
{
  const auto object = addFaulted("A");
  report(id(object), "Mover", "Exception: again\nat Mover.cs");

  const auto& faults = scriptSystem.currentFaults();

  ASSERT_EQ(faults.size(), 1u);
  EXPECT_EQ(faults[0].owner, object->getUUID());
  EXPECT_EQ(faults[0].className, "Mover");
  EXPECT_EQ(faults[0].method, "fixedUpdate");
  EXPECT_EQ(faults[0].message, "Exception: again");
}

TEST_F(ScriptSystemFaultsTest, RemovingTheScriptDropsItsFaultAlone)
{
  const auto removed = addScriptedObject("A", { "Mover" });
  const auto kept = addScriptedObject("B", { "Mover" });
  scriptSystem.start(manager());
  report(id(removed), "Mover");
  report(id(kept), "Mover");
  ASSERT_EQ(scriptSystem.currentFaults().size(), 2u);

  removed->removeComponent(removed->getScripts().front());
  scriptSystem.fixedUpdate(manager(), 0.02f);

  ASSERT_EQ(scriptSystem.currentFaults().size(), 1u);
  EXPECT_EQ(scriptSystem.currentFaults()[0].owner, kept->getUUID());
}

TEST_F(ScriptSystemFaultsTest, StoppingDropsFaultsIncludingOneFromStop)
{
  addFaulted("A");
  ASSERT_EQ(scriptSystem.currentFaults().size(), 1u);
  state.stopHook = [](const std::string& uuid, const std::string& className) { report(uuid, className); };

  scriptSystem.stop(manager());

  EXPECT_TRUE(scriptSystem.currentFaults().empty());
}

TEST_F(ScriptSystemFaultsTest, AReloadDropsFaultsAndAFailedOneKeepsThem)
{
  const auto directory = std::filesystem::temp_directory_path() / "ecs3d-script-faults-reload";
  std::filesystem::remove_all(directory);
  std::filesystem::create_directories(directory);
  ScriptSystem system{ factory(), directory };

  const auto object = addScriptedObject("A", { "Mover" });
  system.start(manager());
  report(id(object), "Mover");

  state.reloadReplaces = false;
  std::ofstream(directory / "one.cs") << "// one";
  system.fixedUpdate(manager(), 1.0f);
  ASSERT_EQ(count("reload"), 1);
  EXPECT_EQ(system.currentFaults().size(), 1u);

  state.reloadReplaces = true;
  std::ofstream(directory / "two.cs") << "// two";
  system.fixedUpdate(manager(), 1.0f);
  ASSERT_EQ(count("reload"), 2);
  EXPECT_TRUE(system.currentFaults().empty());

  std::filesystem::remove_all(directory);
}

TEST_F(ScriptSystemFaultsTest, AFailedAttachKeepsItsFaultUntilTheScriptLeaves)
{
  const auto script = std::make_shared<Script>("Broken");
  ASSERT_TRUE(mainScene->addScript(script));
  state.unresolvedClasses.insert("Broken");
  state.attachSceneHook = [](const std::string& uuid, const std::string& className) { report(uuid, className); };

  scriptSystem.attachAll(*mainScene);
  scriptSystem.attachAll(*mainScene);

  ASSERT_EQ(scriptSystem.currentFaults().size(), 1u);
  EXPECT_EQ(scriptSystem.currentFaults()[0].owner, mainScene->getUUID());

  mainScene->removeScript("Broken");
  scriptSystem.attachAll(*mainScene);

  EXPECT_TRUE(scriptSystem.currentFaults().empty());
}

TEST_F(ScriptSystemFaultsTest, ASceneScriptFaultDropsWhenTheSceneStops)
{
  ASSERT_TRUE(mainScene->addScript(std::make_shared<Script>("Round")));
  scriptSystem.start(*mainScene);
  report(uuids::to_string(mainScene->getUUID()), "Round");
  ASSERT_EQ(scriptSystem.currentFaults().size(), 1u);

  scriptSystem.stop(*mainScene);

  EXPECT_TRUE(scriptSystem.currentFaults().empty());
}

TEST_F(ScriptSystemFaultsTest, ASceneSwitchDropsFaultsAndSwitchingBackReportsThemAgain)
{
  const auto other = std::make_shared<SceneAsset>(
    uuids::uuid::from_string("88888888-8888-8888-8888-888888888888").value(), "Other", scene.componentRegistry);
  ASSERT_TRUE(mainScene->addScript(std::make_shared<Script>("Broken")));
  state.unresolvedClasses.insert("Broken");
  state.attachSceneHook = [](const std::string& uuid, const std::string& className) { report(uuid, className); };
  scriptSystem.attachAll(*mainScene);
  ASSERT_EQ(scriptSystem.currentFaults().size(), 1u);

  scriptSystem.stop(*mainScene);
  scriptSystem.attachAll(*other);
  EXPECT_TRUE(scriptSystem.currentFaults().empty());

  scriptSystem.attachAll(*mainScene);
  EXPECT_EQ(scriptSystem.currentFaults().size(), 1u);
}
