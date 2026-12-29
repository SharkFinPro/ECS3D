#include "ScriptSystemTestFixtures.h"

#include "bindings/ScriptTickBindings.h"
#include "scenes/SceneAsset.h"

#include <algorithm>
#include <string>

using namespace scriptSystemFixtures;

namespace {
  constexpr float step = 0.02f;

  class ScriptSystemTickNeedsTest : public ScriptSystemTest {
  protected:
    void tickOnce()
    {
      scriptSystem.variableUpdate(manager());
      scriptSystem.fixedUpdate(manager(), step);
    }

    [[nodiscard]] bool anyStaleCall() const
    {
      return std::ranges::any_of(state.calls, [](const std::string& entry)
      {
        return entry.starts_with("stale|");
      });
    }
  };
}

TEST_F(ScriptSystemTickNeedsTest, OnlyTheCallsAnInstanceNeedsAreMade)
{
  state.needsByClass["Idle"] = {};
  state.needsByClass["FixedOnly"] = { TickNeed::fixedUpdate };
  state.needsByClass["VariableOnly"] = { TickNeed::variableUpdate };
  const auto idle = addScriptedObject("a", { "Idle" });
  const auto fixed = addScriptedObject("b", { "FixedOnly" });
  const auto variable = addScriptedObject("c", { "VariableOnly" });

  scriptSystem.start(manager());
  tickOnce();

  EXPECT_EQ(count(call("start", idle, "Idle")), 1);
  EXPECT_EQ(count(call("fixed", idle, "Idle")), 0);
  EXPECT_EQ(count(call("variable", idle, "Idle")), 0);
  EXPECT_EQ(count(call("fixed", fixed, "FixedOnly")), 1);
  EXPECT_EQ(count(call("variable", fixed, "FixedOnly")), 0);
  EXPECT_EQ(count(call("fixed", variable, "VariableOnly")), 0);
  EXPECT_EQ(count(call("variable", variable, "VariableOnly")), 1);
}

TEST_F(ScriptSystemTickNeedsTest, AnInstanceAttachedByTheTickIsStartedEvenWhenItNeedsNoCalls)
{
  state.needsByClass["Idle"] = {};
  scriptSystem.start(manager());
  const auto late = addScriptedObject("a", { "Idle" });

  tickOnce();
  tickOnce();

  EXPECT_EQ(count(call("start", late, "Idle")), 1);
  EXPECT_EQ(count(call("fixed", late, "Idle")), 0);
}

TEST_F(ScriptSystemTickNeedsTest, ANeedGainedDuringAPassCountsForAnInstanceNotYetVisited)
{
  state.needsByClass["Target"] = {};
  const auto caller = addScriptedObject("a", { "Caller" });
  const auto target = addScriptedObject("b", { "Target" });
  state.fixedHook = [this](const std::string&, const std::string& className)
  {
    if (className == "Caller")
    {
      state.needsByClass["Target"] = { TickNeed::fixedUpdate };
    }
  };
  scriptSystem.start(manager());

  scriptSystem.fixedUpdate(manager(), step);

  EXPECT_EQ(count(call("fixed", caller, "Caller")), 1);
  EXPECT_EQ(count(call("fixed", target, "Target")), 1);

  state.fixedHook = nullptr;
  state.needsByClass["Target"] = {};
  scriptSystem.fixedUpdate(manager(), step);

  EXPECT_EQ(count(call("fixed", caller, "Caller")), 2);
  EXPECT_EQ(count(call("fixed", target, "Target")), 1);
}

TEST_F(ScriptSystemTickNeedsTest, ARestartTicksTheNewInstanceAndNeverTheOldHandle)
{
  const auto object = addScriptedObject("a", { "Mover" });
  scriptSystem.start(manager());
  scriptSystem.stop(manager());
  state.calls.clear();

  scriptSystem.start(manager());
  tickOnce();

  EXPECT_EQ(count(call("start", object, "Mover")), 1);
  EXPECT_EQ(count(call("fixed", object, "Mover")), 1);
  EXPECT_EQ(count(call("variable", object, "Mover")), 1);
  EXPECT_FALSE(anyStaleCall());
  EXPECT_EQ(state.instances.size(), 1u);
}

TEST_F(ScriptSystemTickNeedsTest, ASceneScriptIsSkippedUnlessItNeedsTheCall)
{
  state.needsByClass["Idle"] = {};
  const auto sceneUUID = uuids::uuid::from_string("00000000-0000-0000-0000-0000000000aa").value();
  SceneAsset asset(sceneUUID, "Main", scene.componentRegistry);
  asset.addScript(std::make_shared<Script>("Idle"));
  asset.addScript(std::make_shared<Script>("Clock"));
  const auto sceneStr = uuids::to_string(sceneUUID);
  scriptSystem.start(asset);

  scriptSystem.variableUpdate(asset);
  scriptSystem.fixedUpdate(asset, step);

  EXPECT_EQ(count(describe("fixed", sceneStr.c_str(), "Idle")), 0);
  EXPECT_EQ(count(describe("variable", sceneStr.c_str(), "Idle")), 0);
  EXPECT_EQ(count(describe("fixed", sceneStr.c_str(), "Clock")), 1);
  EXPECT_EQ(count(describe("variable", sceneStr.c_str(), "Clock")), 1);
}

TEST(ScriptTickBindingsTest, HoldsWhatWasLastReportedForAHandle)
{
  const auto bindings = ScriptTickBindingsProvider::getBindings();

  EXPECT_FALSE(ScriptTickBindingsProvider::needsTick(7, TickNeed::fixedUpdate));

  bindings.setTickNeeds(7, static_cast<int>(TickNeed::fixedUpdate));
  EXPECT_TRUE(ScriptTickBindingsProvider::needsTick(7, TickNeed::fixedUpdate));
  EXPECT_FALSE(ScriptTickBindingsProvider::needsTick(7, TickNeed::variableUpdate));
  EXPECT_FALSE(ScriptTickBindingsProvider::needsTick(8, TickNeed::fixedUpdate));

  bindings.setTickNeeds(7, static_cast<int>(TickNeed::variableUpdate));
  EXPECT_FALSE(ScriptTickBindingsProvider::needsTick(7, TickNeed::fixedUpdate));
  EXPECT_TRUE(ScriptTickBindingsProvider::needsTick(7, TickNeed::variableUpdate));

  bindings.setTickNeeds(7, 0);
  EXPECT_FALSE(ScriptTickBindingsProvider::needsTick(7, TickNeed::variableUpdate));
}
