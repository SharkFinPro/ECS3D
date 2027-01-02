#include "ScriptSystemTestFixtures.h"
#include "ComponentRegistry.h"
#include "Replication.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "scenes/SceneScriptEdits.h"

#include "scenes/SceneAsset.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace {
  using namespace scriptSystemFixtures;

  TEST_F(ScriptSystemTest, AttachWritesTheStoredFieldsOfEveryExposedType)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover", {
      { { "name", "speed" }, { "type", "float" }, { "value", 1.5 } },
      { { "name", "count" }, { "type", "int" }, { "value", 7 } },
      { { "name", "enabled" }, { "type", "bool" }, { "value", true } },
      { { "name", "offset" }, { "type", "vector3" }, { "value", nlohmann::json::array({ 1.0, 2.0, 3.0 }) } }
    });

    scriptSystem.start(manager());

    EXPECT_FLOAT_EQ(state.floats["speed"], 1.5f);
    EXPECT_EQ(state.ints["count"], 7);
    EXPECT_TRUE(state.bools["enabled"]);
    EXPECT_FLOAT_EQ(state.vectors["offset"].x, 1.0f);
    EXPECT_FLOAT_EQ(state.vectors["offset"].y, 2.0f);
    EXPECT_FLOAT_EQ(state.vectors["offset"].z, 3.0f);
    EXPECT_LT(indexOf(call("attach", a, "Mover")), indexOf("setFloat|speed"));
  }

  TEST_F(ScriptSystemTest, SyncFieldsToDataReadsEveryExposedTypeBack)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());
    state.floats["speed"] = 9.5f;
    state.ints["count"] = -4;
    state.bools["enabled"] = true;
    state.vectors["offset"] = glm::vec3(4.0f, 5.0f, 6.0f);

    scriptSystem.syncFieldsToData(manager());

    ASSERT_EQ(script->getFields().size(), 4u);
    EXPECT_EQ(findField(script, "speed").at("type"), "float");
    EXPECT_FLOAT_EQ(findField(script, "speed").at("value").get<float>(), 9.5f);
    EXPECT_EQ(findField(script, "count").at("type"), "int");
    EXPECT_EQ(findField(script, "count").at("value").get<int>(), -4);
    EXPECT_EQ(findField(script, "enabled").at("type"), "bool");
    EXPECT_TRUE(findField(script, "enabled").at("value").get<bool>());
    EXPECT_EQ(findField(script, "offset").at("type"), "vector3");
    EXPECT_EQ(findField(script, "offset").at("value").get<std::vector<float>>(),
              (std::vector<float>{ 4.0f, 5.0f, 6.0f }));
  }

  TEST_F(ScriptSystemTest, ListAndStructFieldsAreWrittenReadBackAndKeptThroughAReload)
  {
    state.exposedByClass["Mover"] = R"([
      { "name": "waves", "type": "list", "element": { "type": "float" } },
      { "name": "spawn", "type": "struct", "fields": [ { "name": "count", "type": "int" } ] }
    ])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover", nlohmann::json::array({
      { { "name", "waves" }, { "type", "list" }, { "value", { 1.5, 2 } } },
      { { "name", "spawn" }, { "type", "struct" }, { "value", { { "count", "bad" } } } } }));

    scriptSystem.start(manager());

    EXPECT_EQ(state.jsons["waves"], "[1.5,2]");
    EXPECT_EQ(count("setSaved|spawn"), 1);

    state.jsons["waves"] = "[4.5]";
    state.jsons["spawn"] = R"({"count":3})";
    scriptSystem.syncFieldsToData(manager());

    EXPECT_EQ(findField(script, "waves").at("value"), nlohmann::json({ 4.5 }));
    EXPECT_EQ(findField(script, "waves").at("element").at("type"), "float");
    EXPECT_EQ(findField(script, "spawn").at("value").at("count"), 3);
    EXPECT_EQ(findField(script, "spawn").at("fields").at(0).at("name"), "count");

    Script reloaded;
    reloaded.loadFromJSON(script->serialize());
    EXPECT_EQ(reloaded.getFields(), script->getFields());
  }

  TEST_F(ScriptSystemTest, ANonFiniteMemberStopsNeitherItsFieldNorTheOthers)
  {
    state.exposedByClass["Mover"] = R"([
      { "name": "spot", "type": "struct", "fields": [ { "name": "size", "type": "float" } ] },
      { "name": "other", "type": "struct", "fields": [ { "name": "count", "type": "int" } ] }
    ])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover", nlohmann::json::array({
      { { "name", "spot" }, { "type", "struct" }, { "value", { { "size", nullptr } } } },
      { { "name", "other" }, { "type", "struct" }, { "value", { { "count", 2 } } } } }));

    scriptSystem.start(manager());

    EXPECT_EQ(count("setJson|spot"), 1);
    EXPECT_EQ(count("setJson|other"), 1);

    state.jsons["other"] = R"({"count":5})";
    scriptSystem.syncFieldsToData(manager());

    EXPECT_TRUE(findField(script, "spot").at("value").at("size").is_null());
    EXPECT_EQ(findField(script, "other").at("value").at("count"), 5);
  }

  TEST_F(ScriptSystemTest, ASavedDescriptionCarriesNoFormerNamesOrRepeatedLabelsAtAnyLevel)
  {
    state.exposedByClass["Mover"] = R"([ { "name": "spawn", "type": "struct", "displayName": "spawn",
      "formerNames": [ "old" ], "fields": [
        { "name": "count", "type": "int", "displayName": "count", "formerNames": [ "total" ] } ] } ])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover", nlohmann::json::array({
      { { "name", "spawn" }, { "type", "struct" }, { "value", { { "total", 4 } } } } }));
    state.jsons["spawn"] = R"({"count":4})";

    scriptSystem.start(manager());
    EXPECT_EQ(state.jsons["spawn"], R"({"total":4})");
    state.jsons["spawn"] = R"({"count":4})";
    scriptSystem.syncFieldsToData(manager());

    const auto saved = findField(script, "spawn");
    EXPECT_FALSE(saved.contains("formerNames"));
    EXPECT_FALSE(saved.contains("displayName"));
    EXPECT_EQ(saved.at("fields").at(0), (nlohmann::json{ { "name", "count" }, { "type", "int" } }));
  }

  TEST_F(ScriptSystemTest, AListElementsDescriptionCarriesNoFormerNames)
  {
    state.exposedByClass["Mover"] = R"([ { "name": "waves", "type": "list", "element": { "type": "struct",
      "fields": [ { "name": "count", "type": "int", "displayName": "count", "formerNames": [ "total" ] } ] } } ])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    state.jsons["waves"] = "[]";

    scriptSystem.start(manager());
    scriptSystem.syncFieldsToData(manager());

    EXPECT_EQ(findField(script, "waves").at("element").at("fields").at(0),
              (nlohmann::json{ { "name", "count" }, { "type", "int" } }));
  }

  TEST_F(ScriptSystemTest, ASavedValueThatNoLongerFitsInPartIsStillRestoredButRefusedAsAnEdit)
  {
    state.exposedByClass["Mover"] = R"([
      { "name": "spot", "type": "struct", "fields": [ { "name": "count", "type": "int" } ] },
      { "name": "waves", "type": "list", "element": { "type": "int" } },
      { "name": "other", "type": "struct", "fields": [] } ])";
    const auto a = fixtures::addObject(scene, "A");
    const nlohmann::json spot = { { "name", "spot" }, { "type", "struct" }, { "value", { { "count", "two" } } } };
    addScript(a, "Mover", nlohmann::json::array({
      spot,
      { { "name", "waves" }, { "type", "list" }, { "value", { 1, "x" } } },
      { { "name", "other" }, { "type", "struct" }, { "value", 3 } } }));

    scriptSystem.start(manager());

    EXPECT_EQ(count("setSaved|spot"), 1);
    EXPECT_EQ(count("setSaved|waves"), 1);
    EXPECT_EQ(count("setSaved|other"), 0);
    EXPECT_EQ(state.jsons["waves"], R"([1,"x"])");

    scriptSystem.applyScriptFieldEdit(a->getUUID(), "Mover", nlohmann::json::array({ spot }));

    EXPECT_EQ(count("setJson|spot"), 1);
  }

  TEST_F(ScriptSystemTest, AFloatThatIsNullReachesTheBridgeAsJson)
  {
    state.exposedByClass["Mover"] = R"([ { "name": "speed", "type": "float" } ])";
    const auto a = fixtures::addObject(scene, "A");
    const nlohmann::json speed = { { "name", "speed" }, { "type", "float" }, { "value", nullptr } };
    addScript(a, "Mover", nlohmann::json::array({ speed }));

    scriptSystem.start(manager());
    scriptSystem.applyScriptFieldEdit(a->getUUID(), "Mover", nlohmann::json::array({ speed }));

    EXPECT_EQ(count("setSaved|speed"), 1);
    EXPECT_EQ(count("setJson|speed"), 2);
    EXPECT_EQ(count("setFloat|speed"), 0);
    EXPECT_EQ(state.jsons["speed"], "null");
  }

  TEST_F(ScriptSystemTest, AVectorWithAPartThatIsNotFiniteReachesTheBridgeAsJson)
  {
    state.exposedByClass["Mover"] = R"([ { "name": "tint", "type": "vector3" } ])";
    const auto a = fixtures::addObject(scene, "A");
    const nlohmann::json tint = { { "name", "tint" }, { "type", "vector3" }, { "value", { nullptr, 5, 2 } } };
    addScript(a, "Mover", nlohmann::json::array({ tint }));

    scriptSystem.start(manager());

    EXPECT_EQ(count("setSaved|tint"), 1);
    EXPECT_EQ(state.jsons["tint"], "[null,5,2]");

    scriptSystem.applyScriptFieldEdit(a->getUUID(), "Mover", nlohmann::json::array({ tint }));

    EXPECT_EQ(count("setJson|tint"), 2);
  }

  TEST_F(ScriptSystemTest, AttachWritesAStoredStringField)
  {
    state.exposedByClass["Mover"] = exposedStringFieldJson;
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover", {
      { { "name", "label" }, { "type", "string" }, { "value", "Player One" } }
    });

    scriptSystem.start(manager());

    EXPECT_EQ(count("setString|label"), 1);
    EXPECT_EQ(state.strings["label"], "Player One");
  }

  TEST_F(ScriptSystemTest, AStoredNonStringValueIsNotWrittenToAStringField)
  {
    // Positive control is AttachWritesAStoredStringField above.
    state.exposedByClass["Mover"] = exposedStringFieldJson;
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover", {
      { { "name", "label" }, { "type", "string" }, { "value", 5 } },
      { { "name", "count" }, { "type", "int" }, { "value", "5" } }
    });

    scriptSystem.start(manager());

    EXPECT_EQ(count("setString|label"), 0);
    EXPECT_EQ(count("setInt|count"), 0);
  }

  TEST_F(ScriptSystemTest, SyncFieldsToDataReadsAStringFieldBack)
  {
    state.exposedByClass["Mover"] = exposedStringFieldJson;
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());
    state.strings["label"] = "Edited";

    scriptSystem.syncFieldsToData(manager());

    ASSERT_EQ(script->getFields().size(), 2u);
    EXPECT_EQ(findField(script, "label").at("type"), "string");
    EXPECT_EQ(findField(script, "label").at("value"), "Edited");
  }

  TEST_F(ScriptSystemTest, SyncFieldsToDataKeepsTheSavedValuesWhenAGetterFaultsTheInstance)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());
    state.floats["speed"] = 4.0f;
    scriptSystem.syncFieldsToData(manager());
    ASSERT_FLOAT_EQ(findField(script, "speed").at("value").get<float>(), 4.0f);
    const auto saved = script->getFields();

    state.floats["speed"] = 9.0f;
    state.readFieldHook = [this](const std::string&) { state.unhealthyClasses.insert("Mover"); };
    scriptSystem.syncFieldsToData(manager());

    EXPECT_EQ(script->getFields(), saved);
  }

  TEST_F(ScriptSystemTest, ApplyScriptFieldEditWritesAStringToAnAttachedInstance)
  {
    state.exposedByClass["Mover"] = exposedStringFieldJson;
    const auto attached = addScriptedObject("A", { "Mover" });
    scriptSystem.start(manager());
    const nlohmann::json edit = nlohmann::json::array({
      { { "name", "label" }, { "type", "string" }, { "value", "Renamed" } }
    });

    scriptSystem.applyScriptFieldEdit(attached->getUUID(), "Mover", edit);

    EXPECT_EQ(state.strings["label"], "Renamed");
  }

  TEST_F(ScriptSystemTest, AStoredFieldWhoseTypeDisagreesWithTheInstanceIsNotWritten)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover", {
      { { "name", "count" }, { "type", "float" }, { "value", 2.5 } },
      { { "name", "ghost" }, { "type", "int" }, { "value", 1 } },
      { { "name", "speed" }, { "type", "float" }, { "value", 3.0 } }
    });

    scriptSystem.start(manager());

    EXPECT_EQ(count("setFloat|speed"), 1);
    EXPECT_FLOAT_EQ(state.floats["speed"], 3.0f);
    EXPECT_EQ(count("setFloat|count"), 0);
    EXPECT_EQ(count("setInt|count"), 0);
    EXPECT_EQ(count("setInt|ghost"), 0);
  }

  TEST_F(ScriptSystemTest, ApplyScriptFieldEditWritesOnlyToAnAttachedInstance)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto attached = addScriptedObject("A", { "Mover" });
    const auto detached = addScriptedObject("B", {});
    scriptSystem.start(manager());
    const nlohmann::json edit = nlohmann::json::array({
      { { "name", "count" }, { "type", "int" }, { "value", 12 } }
    });

    scriptSystem.applyScriptFieldEdit(detached->getUUID(), "Mover", edit);

    EXPECT_EQ(count("setInt|count"), 0);

    scriptSystem.applyScriptFieldEdit(attached->getUUID(), "Mover", edit);

    EXPECT_EQ(count("setInt|count"), 1);
    EXPECT_EQ(state.ints["count"], 12);
  }

  TEST_F(ScriptSystemTest, CollisionBetweenUnscriptedObjectsTouchesNeitherTheRuntimeNorTheScene)
  {
    const auto unknownA = uuids::uuid::from_string("00000000-0000-0000-0000-0000000000a1").value();
    const auto unknownB = uuids::uuid::from_string("00000000-0000-0000-0000-0000000000b1").value();

    scriptSystem.dispatchCollisionEvent(manager(), unknownA, unknownB, CollisionEvent::enter);

    EXPECT_EQ(state.created, 0);
    EXPECT_TRUE(state.calls.empty());

    const auto scripted = addScriptedObject("A", { "Mover" });
    const auto plain = addScriptedObject("B", {});
    scriptSystem.start(manager());
    state.calls.clear();

    scriptSystem.dispatchCollisionEvent(manager(), unknownA, unknownB, CollisionEvent::enter);

    EXPECT_TRUE(state.calls.empty());

    scriptSystem.dispatchCollisionEvent(manager(), plain->getUUID(), unknownA, CollisionEvent::enter);

    EXPECT_TRUE(state.calls.empty());

    scriptSystem.dispatchCollisionEvent(manager(), scripted->getUUID(), unknownB, CollisionEvent::enter);

    EXPECT_EQ(state.calls.size(), 1u);
    EXPECT_EQ(count(call("collision", scripted, "Mover") + "|" + uuids::to_string(unknownB) + "|0"), 1);
  }

  TEST_F(ScriptSystemTest, CollisionEventsReachEachScriptedSideWithThePhaseAndTheOtherObject)
  {
    const auto a = addScriptedObject("A", { "Mover", "Spinner" });
    const auto b = addScriptedObject("B", { "Mover" });
    scriptSystem.start(manager());
    state.calls.clear();

    scriptSystem.dispatchCollisionEvent(manager(), a->getUUID(), b->getUUID(), CollisionEvent::stay);

    EXPECT_EQ(state.calls.size(), 3u);
    EXPECT_EQ(count(call("collision", a, "Mover") + "|" + id(b) + "|1"), 1);
    EXPECT_EQ(count(call("collision", a, "Spinner") + "|" + id(b) + "|1"), 1);
    EXPECT_EQ(count(call("collision", b, "Mover") + "|" + id(a) + "|1"), 1);

    state.calls.clear();
    scriptSystem.dispatchCollisionEvent(manager(), a->getUUID(), b->getUUID(), CollisionEvent::exit);

    EXPECT_EQ(count(call("collision", a, "Mover") + "|" + id(b) + "|2"), 1);
    EXPECT_EQ(count(call("collision", b, "Mover") + "|" + id(a) + "|2"), 1);
  }

  TEST_F(ScriptSystemTest, ADestroyedObjectIsSkippedWhileTheSurvivorStillGetsTheEvent)
  {
    const auto a = addScriptedObject("A", { "Mover" });
    const auto b = addScriptedObject("B", { "Mover" });
    scriptSystem.start(manager());
    state.calls.clear();
    const auto bUUID = b->getUUID();
    const auto bId = id(b);
    manager().removeObject(b);
    manager().deleteObjectsMarkedForDeletion();

    scriptSystem.dispatchCollisionEvent(manager(), a->getUUID(), bUUID, CollisionEvent::exit);

    EXPECT_EQ(state.calls.size(), 1u);
    EXPECT_EQ(count(call("collision", a, "Mover") + "|" + bId + "|2"), 1);
  }
  class ScriptSystemHotReloadTest : public ScriptSystemTest {
  protected:
    std::filesystem::path scriptsDir;
    ScriptSystem reloading{ factory(), makeDir() };

    ~ScriptSystemHotReloadTest() override
    {
      std::error_code ec;
      std::filesystem::remove_all(scriptsDir, ec);
    }

    void writeScript(const std::string& name) const
    {
      std::ofstream file(scriptsDir / name);
      file << "class " << name << " {}";
    }

    void touchScript(const std::string& name) const
    {
      const auto path = scriptsDir / name;
      std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(10));
    }

  private:
    std::filesystem::path makeDir()
    {
      const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
      scriptsDir = std::filesystem::temp_directory_path() / (std::string("ecs3d_scripts_") + info->name());
      std::error_code ec;
      std::filesystem::remove_all(scriptsDir, ec);
      std::filesystem::create_directories(scriptsDir);

      return scriptsDir;
    }
  };

  TEST_F(ScriptSystemHotReloadTest, ReloadsOnceWhenTheScriptDirectoryChangesAfterTheInterval)
  {
    writeScript("Existing.cs");
    const auto a = addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    ASSERT_EQ(count(call("attach", a, "Mover")), 1);
    ASSERT_EQ(count("reload"), 0);

    writeScript("Added.cs");
    reloading.fixedUpdate(manager(), 0.1f);

    EXPECT_EQ(count("reload"), 0);
    EXPECT_EQ(count(call("attach", a, "Mover")), 1);

    reloading.fixedUpdate(manager(), 0.5f);

    EXPECT_EQ(count("reload"), 1);
    EXPECT_EQ(count(call("attach", a, "Mover")), 2);
    EXPECT_EQ(count(call("start", a, "Mover")), 2);

    reloading.fixedUpdate(manager(), 0.6f);
    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
    EXPECT_EQ(count(call("attach", a, "Mover")), 2);
  }

  TEST_F(ScriptSystemHotReloadTest, EditingAnExistingScriptInPlaceReloads)
  {
    writeScript("Existing.cs");
    const auto a = addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    reloading.fixedUpdate(manager(), 0.6f);
    ASSERT_EQ(count("reload"), 0);

    touchScript("Existing.cs");
    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
    EXPECT_EQ(count(call("attach", a, "Mover")), 2);

    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
  }

  TEST_F(ScriptSystemHotReloadTest, DeletingAScriptReloads)
  {
    writeScript("Existing.cs");
    writeScript("Doomed.cs");
    addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    reloading.fixedUpdate(manager(), 0.6f);
    ASSERT_EQ(count("reload"), 0);

    std::filesystem::remove(scriptsDir / "Doomed.cs");
    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
  }

  TEST_F(ScriptSystemHotReloadTest, TheDirectoryIsOnlyCheckedOnceAHalfSecondHasAccumulated)
  {
    writeScript("Existing.cs");
    addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    writeScript("Added.cs");

    reloading.fixedUpdate(manager(), 0.49f);

    EXPECT_EQ(count("reload"), 0);

    reloading.fixedUpdate(manager(), 0.02f);

    EXPECT_EQ(count("reload"), 1);
  }

  TEST_F(ScriptSystemHotReloadTest, ALiveFieldValueIsSavedBeforeTheReloadRecompiles)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover", nlohmann::json::array({
      { { "name", "speed" }, { "type", "float" }, { "value", 1.0 } } }));
    writeScript("Existing.cs");
    reloading.start(manager());
    state.floats["speed"] = 7.5f;

    writeScript("Added.cs");
    reloading.fixedUpdate(manager(), 0.6f);

    ASSERT_EQ(count("reload"), 1);
    EXPECT_FLOAT_EQ(findField(script, "speed").at("value").get<float>(), 7.5f);
  }

  TEST_F(ScriptSystemHotReloadTest, AnUnchangedDirectoryNeverReloads)
  {
    writeScript("Existing.cs");
    addScriptedObject("A", { "Mover" });
    reloading.start(manager());

    for (int i = 0; i < 5; ++i)
    {
      reloading.fixedUpdate(manager(), 0.6f);
    }

    EXPECT_EQ(count("reload"), 0);

    writeScript("Added.cs");
    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
  }

  TEST_F(ScriptSystemHotReloadTest, AReloadTicksTheNewInstanceAndNeverTheOldHandle)
  {
    const auto a = addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    writeScript("Added.cs");

    reloading.fixedUpdate(manager(), 0.6f);
    ASSERT_EQ(count("reload"), 1);
    state.calls.clear();
    reloading.variableUpdate(manager());
    reloading.fixedUpdate(manager(), 0.02f);

    EXPECT_EQ(count(call("variable", a, "Mover")), 1);
    EXPECT_EQ(count(call("fixed", a, "Mover")), 1);
    EXPECT_FALSE(std::ranges::any_of(state.calls, [](const std::string& entry)
    {
      return entry.starts_with("stale|");
    }));
  }

  TEST_F(ScriptSystemHotReloadTest, ACompileErrorKeepsTheAttachedInstancesAndWaitsForTheNextEdit)
  {
    const auto a = addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    ASSERT_EQ(count(call("start", a, "Mover")), 1);
    state.reloadReplaces = false;
    writeScript("Broken.cs");

    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
    EXPECT_EQ(count(call("attach", a, "Mover")), 1);
    EXPECT_EQ(count(call("start", a, "Mover")), 1);
    EXPECT_EQ(count(call("detach", a, "Mover")), 0);
    EXPECT_EQ(count(call("fixed", a, "Mover")), 1);

    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);

    state.reloadReplaces = true;
    writeScript("Fixed.cs");
    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 2);
    EXPECT_EQ(count(call("attach", a, "Mover")), 2);
    EXPECT_EQ(count(call("start", a, "Mover")), 2);
  }

  TEST_F(ScriptSystemHotReloadTest, AFailedReloadKeepsTheInstancesAndTriesAgainOnTheNextInterval)
  {
    const auto a = addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    state.reloadThrows = true;
    writeScript("Broken.cs");

    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
    EXPECT_EQ(count(call("attach", a, "Mover")), 1);
    EXPECT_EQ(count(call("detach", a, "Mover")), 0);
    EXPECT_EQ(count(call("fixed", a, "Mover")), 1);

    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 2);
    EXPECT_EQ(count(call("attach", a, "Mover")), 1);
  }

  TEST_F(ScriptSystemTest, SyncFieldsToDataCarriesTheReportedDisplayName)
  {
    state.exposedByClass["Mover"] =
      R"([{"name":"m_speed","displayName":"Top Speed","type":"float"},{"name":"count","type":"int"}])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());

    scriptSystem.syncFieldsToData(manager());

    ASSERT_EQ(script->getFields().size(), 2u);
    EXPECT_EQ(findField(script, "m_speed").at("displayName"), "Top Speed");
    EXPECT_EQ(findField(script, "m_speed").at("name"), "m_speed");
    EXPECT_FALSE(findField(script, "count").contains("displayName"));
    EXPECT_EQ(findField(script, "count").at("type"), "int");
  }

  TEST_F(ScriptSystemTest, SyncFieldsToDataCarriesTheReportedAssetKind)
  {
    state.exposedByClass["Spawner"] =
      R"([{"name":"m_prefab","type":"string","asset":"prefab"},{"name":"m_label","type":"string"},)"
      R"({"name":"m_clip","type":"string","asset":"animationClip"}])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Spawner");
    scriptSystem.start(manager());

    scriptSystem.syncFieldsToData(manager());

    ASSERT_EQ(script->getFields().size(), 3u);
    EXPECT_EQ(findField(script, "m_clip").at("asset"), "animationClip");
    EXPECT_EQ(findField(script, "m_prefab").at("asset"), "prefab");
    EXPECT_FALSE(findField(script, "m_label").contains("asset"));
    EXPECT_EQ(findField(script, "m_label").at("type"), "string");
  }

  TEST_F(ScriptSystemTest, SyncFieldsToDataCarriesTheReportedColorMark)
  {
    state.exposedByClass["Lamp"] =
      R"([{"name":"m_tint","type":"vector3","color":true},{"name":"m_axis","type":"vector3"}])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Lamp");
    scriptSystem.start(manager());

    scriptSystem.syncFieldsToData(manager());

    ASSERT_EQ(script->getFields().size(), 2u);
    EXPECT_EQ(findField(script, "m_tint").at("color"), true);
    EXPECT_FALSE(findField(script, "m_axis").contains("color"));
  }

  const char* const renamedFieldJson =
    R"([{"name":"velocity","type":"float","formerNames":["speed"],"tooltip":"t","later":{"a":1}}])";

  TEST_F(ScriptSystemTest, DescriptiveKeysReachTheBlobAndFormerNamesDoNot)
  {
    state.exposedByClass["Mover"] = renamedFieldJson;
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());
    state.floats["velocity"] = 2.0f;

    scriptSystem.syncFieldsToData(manager());

    const nlohmann::json expected = { { "name", "velocity" }, { "type", "float" }, { "value", 2.0 },
                                      { "tooltip", "t" }, { "later", { { "a", 1 } } } };
    EXPECT_EQ(findField(script, "velocity"), expected);
  }

  TEST_F(ScriptSystemTest, ASavedValueUnderAFormerNameReachesTheRenamedField)
  {
    state.exposedByClass["Mover"] = renamedFieldJson;
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover", { { { "name", "speed" }, { "type", "float" }, { "value", 3.0 } } });

    scriptSystem.start(manager());

    EXPECT_EQ(count("setFloat|velocity"), 1);
    EXPECT_FLOAT_EQ(state.floats["velocity"], 3.0f);
    EXPECT_EQ(count("setFloat|speed"), 0);
  }

  TEST_F(ScriptSystemTest, ASavedValueUnderTheNewNameBeatsTheFormerOne)
  {
    state.exposedByClass["Mover"] = renamedFieldJson;
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover", { { { "name", "velocity" }, { "type", "float" }, { "value", 4.0 } },
                            { { "name", "speed" }, { "type", "float" }, { "value", 3.0 } } });

    scriptSystem.start(manager());

    EXPECT_EQ(count("setFloat|velocity"), 1);
    EXPECT_FLOAT_EQ(state.floats["velocity"], 4.0f);
  }

  TEST_F(ScriptSystemTest, ASceneScriptTakesASavedValueUnderAFormerName)
  {
    state.exposedByClass["Director"] = renamedFieldJson;
    const auto director = std::make_shared<Script>("Director");
    director->setFields({ { { "name", "speed" }, { "type", "float" }, { "value", 3.0 } } });
    const auto sceneAsset = std::make_shared<SceneAsset>(
      uuids::uuid::from_string("99999999-9999-9999-9999-999999999999").value(), "S", scene.componentRegistry);
    ASSERT_TRUE(sceneAsset->addScript(director));

    scriptSystem.start(*sceneAsset);

    EXPECT_FLOAT_EQ(state.floats["velocity"], 3.0f);

    scriptSystem.syncFieldsToData(*sceneAsset);

    ASSERT_EQ(director->getFields().size(), 1u);
    EXPECT_EQ(director->getFields().at(0).at("name"), "velocity");
    EXPECT_EQ(director->getFields().at(0).at("tooltip"), "t");
  }

  constexpr auto jsonFieldsJson =
    R"([{"name":"cell","type":"vector2"},{"name":"mode","type":"enum","options":["Idle","Chase"]}])";

  TEST_F(ScriptSystemTest, VectorTwoAndEnumFieldsRoundTripAsJson)
  {
    state.exposedByClass["Mover"] = jsonFieldsJson;
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover", {
      { { "name", "cell" }, { "type", "vector2" }, { "value", nlohmann::json::array({ 1.5, -2.0 }) } },
      { { "name", "mode" }, { "type", "enum" }, { "value", "Chase" } }
    });

    scriptSystem.start(manager());

    EXPECT_EQ(count("setJson|cell"), 1);
    EXPECT_EQ(state.jsons["cell"], "[1.5,-2.0]");
    EXPECT_EQ(state.jsons["mode"], "\"Chase\"");

    state.jsons["cell"] = "[3.0,4.0]";
    state.jsons["mode"] = "\"Idle\"";
    scriptSystem.syncFieldsToData(manager());

    EXPECT_EQ(findField(script, "cell").at("value"), nlohmann::json::array({ 3.0, 4.0 }));
    EXPECT_EQ(findField(script, "mode").at("value"), "Idle");
    EXPECT_EQ(findField(script, "mode").at("options"), nlohmann::json::array({ "Idle", "Chase" }));

    // Text the runtime could not produce leaves the empty fallback.
    state.jsons["cell"] = "";
    scriptSystem.syncFieldsToData(manager());

    EXPECT_EQ(findField(script, "cell").at("value"), "");
    EXPECT_EQ(findField(script, "mode").at("value"), "Idle");
  }

  // The edit carries floats widened to double, so the runtime has to report the same doubles.
  TEST_F(ScriptSystemTest, AVectorTwoEditCanStillBeUndoneAfterASnapshotSync)
  {
    state.exposedByClass["Director"] = jsonFieldsJson;
    const auto sceneAsset = std::make_shared<SceneAsset>(
      uuids::uuid::from_string("99999999-9999-9999-9999-999999999999").value(), "S", scene.componentRegistry);
    const auto director = std::make_shared<Script>("Director");
    ASSERT_TRUE(sceneAsset->addScript(director));
    scriptSystem.start(*sceneAsset);
    state.jsons["cell"] = "[1.0,2.0]";
    state.jsons["mode"] = "\"Idle\"";
    scriptSystem.syncFieldsToData(*sceneAsset);
    auto fields = director->getFields();
    fields.at(0)["value"] = { 0.1f, 0.0f };
    const auto edit = replication::buildSetSceneScriptFields("Director", fields);

    edits::EditHistory history;
    const auto command = edits::commandForSceneEdit(edit, *sceneAsset->getObjectManager(), nullptr, sceneAsset.get());
    ASSERT_TRUE(command.has_value());
    history.record(*command);
    ASSERT_EQ(replication::applySceneScriptEdit(*sceneAsset, edit), replication::SceneEditResult::applied);
    scriptSystem.applySceneScriptFieldEdit(sceneAsset->getUUID(), "Director", fields);
    state.jsons["cell"] = "[0.10000000149011612,0.0]";
    scriptSystem.syncFieldsToData(*sceneAsset);

    EXPECT_TRUE(history.undo(*sceneAsset->getObjectManager(), nullptr, sceneAsset.get()).ok());
  }

  TEST_F(ScriptSystemHotReloadTest, VectorTwoAndEnumValuesSurviveAReload)
  {
    state.exposedByClass["Mover"] = jsonFieldsJson;
    writeScript("Existing.cs");
    const auto a = fixtures::addObject(scene, "A");
    addScript(a, "Mover");
    reloading.start(manager());
    state.jsons["cell"] = "[5.0,6.0]";
    state.jsons["mode"] = "\"Chase\"";
    const auto writes = count("setJson|mode");
    writeScript("Added.cs");

    reloading.fixedUpdate(manager(), 0.6f);

    ASSERT_EQ(count("reload"), 1);
    EXPECT_GT(count("setJson|mode"), writes);
    EXPECT_EQ(state.jsons["cell"], "[5.0,6.0]");
    EXPECT_EQ(state.jsons["mode"], "\"Chase\"");
  }

  TEST_F(ScriptSystemTest, ADuplicateMadeDuringPlayWritesTheRetargetedReferenceToItsInstance)
  {
    state.exposedByClass["Door"] = R"([{"name":"button","type":"string","object":true}])";
    const auto root = fixtures::addObject(scene, "Root");
    const auto child = fixtures::addChildObject(scene, "Button", root);
    addScript(root, "Door", { { { "name", "button" }, { "type", "string" }, { "object", true },
                                { "value", uuids::to_string(child->getUUID()) } } });
    manager().start();
    scriptSystem.start(manager());
    ASSERT_EQ(state.strings["button"], uuids::to_string(child->getUUID()));

    manager().duplicateObject(root);
    scriptSystem.attachAll(manager());

    const auto& copy = manager().getObjects().back();
    ASSERT_NE(copy, root);
    EXPECT_EQ(state.strings["button"], uuids::to_string(copy->getChildren().at(0)->getUUID()));
  }

  TEST_F(ScriptSystemTest, ABatchDuplicateDuringPlayWritesTheOtherCopyToItsInstance)
  {
    state.exposedByClass["Door"] = R"([{"name":"button","type":"string","object":true}])";
    const auto door = fixtures::addObject(scene, "Door");
    const auto button = fixtures::addObject(scene, "Button");
    addScript(door, "Door", { { { "name", "button" }, { "type", "string" }, { "object", true },
                                { "value", uuids::to_string(button->getUUID()) } } });
    manager().start();
    scriptSystem.start(manager());

    ASSERT_EQ(replication::applySceneEdit(manager(), replication::buildBatch({
                replication::buildDuplicateObject(door->getUUID()),
                replication::buildDuplicateObject(button->getUUID()) })),
              replication::SceneEditResult::applied);
    scriptSystem.attachAll(manager());

    const auto& buttonCopy = manager().getObjects().back();
    ASSERT_NE(buttonCopy, button);
    EXPECT_EQ(state.strings["button"], uuids::to_string(buttonCopy->getUUID()));
  }

  TEST_F(ScriptSystemHotReloadTest, AFieldRenamedByAReloadKeepsItsValue)
  {
    state.exposedByClass["Mover"] = R"([{"name":"speed","type":"float"}])";
    writeScript("Existing.cs");
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    reloading.start(manager());
    state.floats["speed"] = 6.0f;
    state.exposedByClass["Mover"] = renamedFieldJson;
    // The instance keeps its cached fields until the reload, so the old value is read under the old name.
    writeScript("Added.cs");

    reloading.fixedUpdate(manager(), 0.6f);

    ASSERT_EQ(count("reload"), 1);
    EXPECT_FLOAT_EQ(state.floats["velocity"], 6.0f);
  }

  TEST_F(ScriptSystemTest, ADisplayNameEqualToTheFieldNameIsNotStored)
  {
    state.exposedByClass["Mover"] =
      R"([{"name":"speed","displayName":"speed","type":"float"},{"name":"count","displayName":"Count","type":"int"}])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());

    scriptSystem.syncFieldsToData(manager());

    EXPECT_FALSE(findField(script, "speed").contains("displayName"));
    EXPECT_EQ(findField(script, "count").at("displayName"), "Count");
  }

  TEST_F(ScriptSystemTest, AChangedDisplayNameKeepsTheStoredValue)
  {
    state.exposedByClass["Mover"] = R"([{"name":"speed","displayName":"Old Label","type":"float"}])";
    const auto a = fixtures::addObject(scene, "A");
    const auto script = addScript(a, "Mover");
    scriptSystem.start(manager());
    state.floats["speed"] = 3.0f;
    scriptSystem.syncFieldsToData(manager());
    ASSERT_EQ(findField(script, "speed").at("displayName"), "Old Label");
    scriptSystem.stop(manager());

    state.floats["speed"] = 0.0f;
    state.exposedByClass["Mover"] = R"([{"name":"speed","displayName":"New Label","type":"float"}])";
    scriptSystem.start(manager());
    scriptSystem.syncFieldsToData(manager());

    EXPECT_EQ(findField(script, "speed").at("displayName"), "New Label");
    EXPECT_FLOAT_EQ(findField(script, "speed").at("value").get<float>(), 3.0f);
  }

  class StoppedSceneReloadTest : public ScriptSystemHotReloadTest {
  protected:
    std::shared_ptr<SceneAsset> stoppedScene = std::make_shared<SceneAsset>(
      uuids::uuid::from_string("99999999-9999-9999-9999-999999999999").value(), "Stopped", scene.componentRegistry);

    std::shared_ptr<Script> addScriptToStoppedScene(const std::string& className)
    {
      const auto object = std::make_shared<Object>("Scripted");
      stoppedScene->getObjectManager()->addObject(object);

      return addScript(object, className);
    }
  };

  TEST_F(StoppedSceneReloadTest, AChangeIsCompiledOnlyAfterTheThrottleInterval)
  {
    writeScript("Existing.cs");
    reloading.warmUp();

    writeScript("Added.cs");

    EXPECT_FALSE(reloading.pollScriptChanges(*stoppedScene, 0.1f));
    EXPECT_EQ(count("reload"), 0);

    EXPECT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.5f));
    EXPECT_EQ(count("reload"), 1);
  }

  TEST_F(StoppedSceneReloadTest, ANewlyCompiledClassIsAttachedWithoutStartAndExposesItsFields)
  {
    state.exposedByClass["Fresh"] = exposedFieldsJson;
    state.unresolvedClasses.insert("Fresh");
    state.floats["speed"] = 4.5f;
    const auto script = addScriptToStoppedScene("Fresh");
    reloading.warmUp();
    reloading.attachAll(*stoppedScene);
    ASSERT_TRUE(script->getFields().empty());

    state.unresolvedClasses.clear();
    writeScript("Fresh.cs");

    ASSERT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));

    const auto speed = findField(script, "speed");
    ASSERT_FALSE(speed.is_null());
    EXPECT_FLOAT_EQ(speed.at("value").get<float>(), 4.5f);
    EXPECT_EQ(script->getFields().size(), 4u);
    EXPECT_EQ(std::ranges::count_if(state.calls, [](const std::string& entry) {
      return entry.starts_with("start|") || entry.starts_with("fixed|") || entry.starts_with("variable|");
    }), 0);
  }

  TEST_F(StoppedSceneReloadTest, NothingHappensWhenTheSourcesDidNotChange)
  {
    writeScript("Existing.cs");
    addScriptToStoppedScene("Mover");
    reloading.warmUp();
    reloading.attachAll(*stoppedScene);
    const auto callsBefore = state.calls.size();

    EXPECT_FALSE(reloading.pollScriptChanges(*stoppedScene, 0.6f));
    EXPECT_FALSE(reloading.pollScriptChanges(*stoppedScene, 0.6f));

    EXPECT_EQ(count("reload"), 0);
    EXPECT_EQ(state.calls.size(), callsBefore);

    writeScript("Added.cs");

    EXPECT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));
  }

  TEST_F(StoppedSceneReloadTest, ACompileErrorReportsNoReplacementAndIsNotRetried)
  {
    addScriptToStoppedScene("Mover");
    reloading.warmUp();
    state.reloadReplaces = false;
    writeScript("Broken.cs");

    EXPECT_FALSE(reloading.pollScriptChanges(*stoppedScene, 0.6f));
    EXPECT_FALSE(reloading.pollScriptChanges(*stoppedScene, 0.6f));

    EXPECT_EQ(count("reload"), 1);
  }

  TEST_F(StoppedSceneReloadTest, TheRunningPathStillReloadsAndStartsTheInstancesAgain)
  {
    const auto a = addScriptedObject("A", { "Mover" });
    reloading.start(manager());
    writeScript("Added.cs");

    reloading.fixedUpdate(manager(), 0.6f);

    EXPECT_EQ(count("reload"), 1);
    EXPECT_EQ(count(call("start", a, "Mover")), 2);
  }

  TEST_F(StoppedSceneReloadTest, AFailingRuntimeFactoryIsNotRetriedByThePoll)
  {
    int attempts = 0;
    ScriptSystem failing{ [&attempts]() -> std::unique_ptr<ScriptRuntime>
    {
      ++attempts;
      throw std::runtime_error("init failed");
    }, scriptsDir };

    for (int i = 0; i < 5; ++i)
    {
      EXPECT_FALSE(failing.pollScriptChanges(*stoppedScene, 0.6f));
    }

    EXPECT_EQ(attempts, 0);

    reloading.warmUp();
    writeScript("Added.cs");

    EXPECT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));
  }

  TEST_F(StoppedSceneReloadTest, AHugeDtBanksNoMoreThanOneInterval)
  {
    reloading.warmUp();
    writeScript("One.cs");

    EXPECT_TRUE(reloading.pollScriptChanges(*stoppedScene, 1.0e9f));
    writeScript("Two.cs");

    EXPECT_FALSE(reloading.pollScriptChanges(*stoppedScene, 0.1f));
    EXPECT_EQ(count("reload"), 1);
    EXPECT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.5f));
    EXPECT_EQ(count("reload"), 2);
  }

  TEST_F(StoppedSceneReloadTest, AMissingScriptDirectoryDoesNotThrow)
  {
    std::filesystem::remove_all(scriptsDir);
    ScriptSystem missing{ factory(), scriptsDir / "nope" };
    missing.warmUp();

    bool replaced = true;
    EXPECT_NO_THROW(replaced = missing.pollScriptChanges(*stoppedScene, 0.6f));
    EXPECT_FALSE(replaced);
  }

  TEST_F(StoppedSceneReloadTest, StartingAfterAStoppedReloadStartsEachScriptOnceAndDeliversLoadedOnce)
  {
    const auto object = std::make_shared<Object>("Scripted");
    stoppedScene->getObjectManager()->addObject(object);
    addScript(object, "Mover");
    ASSERT_TRUE(stoppedScene->addScript(std::make_shared<Script>("Director")));
    reloading.warmUp();
    writeScript("Added.cs");
    ASSERT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));

    reloading.start(*stoppedScene);

    const auto sceneId = uuids::to_string(stoppedScene->getUUID());
    EXPECT_EQ(count(call("start", object, "Mover")), 1);
    EXPECT_EQ(count(describe("start", sceneId.c_str(), "Director")), 1);
    ASSERT_EQ(state.sceneEvents.size(), 1u);
    EXPECT_EQ(state.sceneEvents.front().event, static_cast<int>(SceneEvent::loaded));
  }

  TEST_F(StoppedSceneReloadTest, AFieldEditedWhileStoppedSurvivesTheReload)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto object = std::make_shared<Object>("Scripted");
    stoppedScene->getObjectManager()->addObject(object);
    const auto script = addScript(object, "Mover");
    reloading.warmUp();
    reloading.attachAll(*stoppedScene);

    const nlohmann::json edited = nlohmann::json::array({
      { { "name", "speed" }, { "type", "float" }, { "value", 7.5 } } });
    script->setFields(edited);
    reloading.applyScriptFieldEdit(object->getUUID(), "Mover", edited);
    writeScript("Added.cs");

    ASSERT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));

    EXPECT_FLOAT_EQ(findField(script, "speed").at("value").get<float>(), 7.5f);
  }

  TEST_F(StoppedSceneReloadTest, ALiveFieldValueIsSavedBeforeAStoppedReloadRecompiles)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto object = std::make_shared<Object>("Scripted");
    stoppedScene->getObjectManager()->addObject(object);
    const auto script = addScript(object, "Mover", nlohmann::json::array({
      { { "name", "speed" }, { "type", "float" }, { "value", 1.0 } } }));
    reloading.warmUp();
    reloading.attachAll(*stoppedScene);
    state.floats["speed"] = 7.5f;
    writeScript("Added.cs");

    ASSERT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));

    EXPECT_FLOAT_EQ(findField(script, "speed").at("value").get<float>(), 7.5f);
  }

  TEST_F(StoppedSceneReloadTest, RemovingTheScriptAfterAStoppedReloadDetachesItOnTheNextAttachAll)
  {
    const auto object = std::make_shared<Object>("Scripted");
    stoppedScene->getObjectManager()->addObject(object);
    const auto script = addScript(object, "Mover");
    reloading.warmUp();
    writeScript("Added.cs");
    ASSERT_TRUE(reloading.pollScriptChanges(*stoppedScene, 0.6f));
    ASSERT_EQ(count(call("attach", object, "Mover")), 1);
    ASSERT_EQ(count(call("detach", object, "Mover")), 0);

    object->removeComponent(script);
    reloading.attachAll(*stoppedScene);

    EXPECT_EQ(count(call("detach", object, "Mover")), 1);
  }
}
