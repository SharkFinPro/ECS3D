#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "SceneScriptsPanelLogic.h"
#include "assets/AssetRegistry.h"
#include "objects/components/Script.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneScriptEdits.h"
#include "Replication.h"

#include <nlohmann/json.hpp>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
  using Names = std::vector<std::string>;

  const auto sceneUUID = uuids::uuid::from_string("66666666-6666-6666-6666-666666666666").value();

  void addScriptAsset(AssetRegistry& registry, const std::string& path, const std::string& className,
                      const AssetType type = AssetType::Script, const ScriptKind kind = ScriptKind::Either)
  {
    AssetRecord record;
    static int counter = 0;
    char text[40];
    std::snprintf(text, sizeof(text), "00000000-0000-0000-0000-%012d", ++counter);
    record.uuid = uuids::uuid::from_string(text).value();
    record.type = type;
    record.path = path;
    record.className = className;
    record.scriptKind = kind;
    registry.registerAsset(record);
  }

  std::shared_ptr<SceneAsset> makeScene(const Names& classes)
  {
    auto registry = std::make_shared<ComponentRegistry>();
    registerDataComponents(*registry);
    auto scene = std::make_shared<SceneAsset>(sceneUUID, "Main", registry);

    for (const auto& name : classes)
    {
      EXPECT_TRUE(scene->addScript(std::make_shared<Script>(name)));
    }

    return scene;
  }

  Names namesOf(const SceneAsset& scene)
  {
    Names names;
    for (const auto& script : scene.getScripts())
    {
      names.push_back(script->getClassName());
    }

    return names;
  }
}

TEST(SceneScriptsPanelTest, AvailableClassesExcludeAttachedOnesAndAreSortedAndUnique)
{
  AssetRegistry assets;
  addScriptAsset(assets, "scripts/Zeta.cs", "Zeta");
  addScriptAsset(assets, "scripts/Alpha.cs", "Alpha");
  addScriptAsset(assets, "scripts/Beta.cs", "Beta");
  addScriptAsset(assets, "scripts/AlphaCopy.cs", "Alpha");

  const auto scene = makeScene({ "Beta" });

  EXPECT_EQ(sceneScriptPanel::availableClasses(assets, scene->getScripts()), (Names{ "Alpha", "Zeta" }));

  const auto empty = makeScene({});
  EXPECT_EQ(sceneScriptPanel::availableClasses(assets, empty->getScripts()), (Names{ "Alpha", "Beta", "Zeta" }));
}

TEST(SceneScriptsPanelTest, AvailableClassesSkipNonScriptAssetsAndBlankClassNames)
{
  AssetRegistry assets;
  addScriptAsset(assets, "scripts/Real.cs", "Real");
  addScriptAsset(assets, "models/Thing.obj", "NotAScript", AssetType::Model);
  addScriptAsset(assets, "scripts/Blank.cs", "");
  addScriptAsset(assets, "scripts/OnlyObjects.cs", "OnlyObjects", AssetType::Script, ScriptKind::Object);
  addScriptAsset(assets, "scripts/OnlyScenes.cs", "OnlyScenes", AssetType::Script, ScriptKind::Scene);

  const auto scene = makeScene({});

  EXPECT_EQ(sceneScriptPanel::availableClasses(assets, scene->getScripts()), (Names{ "OnlyScenes", "Real" }));
}

TEST(SceneScriptsPanelTest, ReorderTargetIsTheNeighborAndNothingAtTheEdges)
{
  EXPECT_EQ(sceneScriptPanel::reorderTarget(1, 3, true), std::optional<std::size_t>(0));
  EXPECT_EQ(sceneScriptPanel::reorderTarget(1, 3, false), std::optional<std::size_t>(2));
  EXPECT_EQ(sceneScriptPanel::reorderTarget(2, 3, true), std::optional<std::size_t>(1));
  EXPECT_EQ(sceneScriptPanel::reorderTarget(0, 3, false), std::optional<std::size_t>(1));

  EXPECT_FALSE(sceneScriptPanel::reorderTarget(0, 3, true).has_value());
  EXPECT_FALSE(sceneScriptPanel::reorderTarget(2, 3, false).has_value());
  EXPECT_FALSE(sceneScriptPanel::reorderTarget(0, 1, true).has_value());
  EXPECT_FALSE(sceneScriptPanel::reorderTarget(0, 1, false).has_value());
  EXPECT_FALSE(sceneScriptPanel::reorderTarget(3, 3, true).has_value());
}

TEST(SceneScriptsPanelTest, ChosenReorderIndexMovesTheScriptExactlyOnePlace)
{
  const Names order = { "Alpha", "Beta", "Gamma" };

  for (const bool up : { true, false })
  {
    for (std::size_t i = 0; i < order.size(); ++i)
    {
      const auto scene = makeScene(order);
      const auto target = sceneScriptPanel::reorderTarget(i, order.size(), up);

      if (!target)
      {
        // The edge rows: the panel disables the button, and the server would refuse the move anyway.
        EXPECT_TRUE((up && i == 0) || (!up && i == order.size() - 1));
        EXPECT_EQ(replication::applySceneScriptEdit(*scene,
                    replication::buildReorderSceneScript(order[i], up ? 0 : order.size())),
                  replication::SceneEditResult::rejected);
        EXPECT_EQ(namesOf(*scene), order);
        continue;
      }

      EXPECT_EQ(replication::applySceneScriptEdit(*scene, replication::buildReorderSceneScript(order[i], *target)),
                replication::SceneEditResult::applied);

      Names expected = order;
      const auto neighbor = up ? i - 1 : i + 1;
      std::swap(expected[i], expected[neighbor]);
      EXPECT_EQ(namesOf(*scene), expected) << "index " << i << (up ? " up" : " down");
    }
  }
}

namespace {
  using namespace std::chrono_literals;
  using sceneScriptPanel::Clock;

  struct FakeClock {
    Clock::time_point now{};

    void advance(const Clock::duration by)
    {
      now += by;
    }

    [[nodiscard]] sceneScriptPanel::NowFunction function()
    {
      return [this] { return now; };
    }
  };

  const auto fieldsV0 = nlohmann::json::parse(R"([{"name":"speed","type":"float","value":3}])");
  const auto fieldsV1 = nlohmann::json::parse(R"([{"name":"speed","type":"float","value":4},)"
                                              R"({"name":"on","type":"bool","value":false}])");
  const auto fieldsV2 = nlohmann::json::parse(R"([{"name":"speed","type":"float","value":4},)"
                                              R"({"name":"on","type":"bool","value":true}])");

  constexpr sceneScriptPanel::FieldEditTracker::WidgetId none = 0;
  constexpr sceneScriptPanel::FieldEditTracker::WidgetId field = 7;

  sceneScriptPanel::FieldEditTracker::ReplicatedLookup lookupOf(const nlohmann::json& replicated)
  {
    return [&replicated](const std::string& className) -> const nlohmann::json* {
      return className == "Alpha" ? &replicated : nullptr;
    };
  }
}

TEST(SceneScriptsPanelTest, FieldEditIsSentWhileTheWidgetIsHeld)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);

  const auto update = tracker.poll(lookupOf(fieldsV0), field);

  ASSERT_EQ(update.sends.size(), 1u);
  EXPECT_EQ(update.sends[0].first, "Alpha");
  EXPECT_EQ(update.sends[0].second, fieldsV1);
  EXPECT_TRUE(update.finished.empty());
}

TEST(SceneScriptsPanelTest, HeldValueIsNotResentUntilItChanges)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV0), field).sends.size(), 1u);
  EXPECT_TRUE(tracker.poll(lookupOf(fieldsV0), field).sends.empty());

  tracker.edit("Alpha", fieldsV2, fieldsV1, field);
  const auto update = tracker.poll(lookupOf(fieldsV1), field);

  ASSERT_EQ(update.sends.size(), 1u);
  EXPECT_EQ(update.sends[0].second, fieldsV2);
}

TEST(SceneScriptsPanelTest, ReleaseReportsOneGestureFromTheValueItStartedAt)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV0), field).sends.size(), 1u);

  // The server echoed the mid-drag value, so the replicated blob no longer holds the starting one.
  tracker.edit("Alpha", fieldsV2, fieldsV1, field);
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV1), field).sends.size(), 1u);

  const auto update = tracker.poll(lookupOf(fieldsV1), none);

  EXPECT_TRUE(update.sends.empty());
  ASSERT_EQ(update.finished.size(), 1u);
  EXPECT_EQ(update.finished[0].className, "Alpha");
  EXPECT_EQ(update.finished[0].before, fieldsV0);
  EXPECT_EQ(update.finished[0].after, fieldsV2);

  // Still shown, so the widget does not snap back before the last echo arrives.
  ASSERT_NE(tracker.shown("Alpha"), nullptr);
  EXPECT_EQ(*tracker.shown("Alpha"), fieldsV2);
  EXPECT_TRUE(tracker.poll(lookupOf(fieldsV1), none).finished.empty());
}

TEST(SceneScriptsPanelTest, AnotherWidgetTakingOverEndsTheGesture)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);
  ASSERT_TRUE(tracker.poll(lookupOf(fieldsV0), field).finished.empty());

  // A Remove or Play button pressed while a text field still had the keyboard.
  const auto update = tracker.poll(lookupOf(fieldsV0), field + 1);

  ASSERT_EQ(update.finished.size(), 1u);
  EXPECT_EQ(update.finished[0].before, fieldsV0);
  EXPECT_EQ(update.finished[0].after, fieldsV1);
}

TEST(SceneScriptsPanelTest, ChangeMadeAndReleasedInOneFrameIsSentAndReported)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);

  const auto update = tracker.poll(lookupOf(fieldsV0), none);

  EXPECT_EQ(update.sends.size(), 1u);
  EXPECT_EQ(update.finished.size(), 1u);
}

TEST(SceneScriptsPanelTest, DraggingBackToTheStartSendsItAndReportsNoChange)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV0), field).sends.size(), 1u);
  tracker.edit("Alpha", fieldsV0, fieldsV1, field);

  const auto update = tracker.poll(lookupOf(fieldsV1), none);

  ASSERT_EQ(update.sends.size(), 1u);
  EXPECT_EQ(update.sends[0].second, fieldsV0);
  ASSERT_EQ(update.finished.size(), 1u);
  EXPECT_EQ(update.finished[0].before, update.finished[0].after);
}

TEST(SceneScriptsPanelTest, CopyIsDroppedWhenTheReplicatedBlobEqualsIt)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);

  EXPECT_EQ(tracker.poll(lookupOf(fieldsV1), field).sends.size(), 1u);
  EXPECT_NE(tracker.shown("Alpha"), nullptr) << "a held copy stays even when echoed";

  EXPECT_EQ(tracker.poll(lookupOf(fieldsV1), none).finished.size(), 1u);
  EXPECT_EQ(tracker.shown("Alpha"), nullptr);
}

TEST(SceneScriptsPanelTest, CopyIsDroppedWhenTheTimeoutPassesAfterRelease)
{
  FakeClock clock;
  clock.advance(10s);
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV0), field).sends.size(), 1u);

  clock.advance(10s);
  EXPECT_TRUE(tracker.poll(lookupOf(fieldsV0), field).finished.empty());
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV0), none).finished.size(), 1u);

  clock.advance(499ms);
  EXPECT_TRUE(tracker.poll(lookupOf(fieldsV0), none).sends.empty());
  EXPECT_NE(tracker.shown("Alpha"), nullptr);

  clock.advance(1ms);
  EXPECT_TRUE(tracker.poll(lookupOf(fieldsV0), none).sends.empty());
  EXPECT_EQ(tracker.shown("Alpha"), nullptr);
}

TEST(SceneScriptsPanelTest, ClassDisappearingEndsItsGestureWithNothingToUndo)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Beta", fieldsV1, fieldsV0, field);

  // The lookup only knows Alpha, so Beta has left the scene.
  const auto update = tracker.poll(lookupOf(fieldsV0), field);

  EXPECT_TRUE(update.sends.empty());
  ASSERT_EQ(update.finished.size(), 1u);
  EXPECT_EQ(update.finished[0].before, update.finished[0].after);
  EXPECT_EQ(tracker.shown("Beta"), nullptr);
}

TEST(SceneScriptsPanelTest, ReEditBeforeTheEchoStartsFromTheReleasedCopy)
{
  FakeClock clock;
  sceneScriptPanel::FieldEditTracker tracker(500ms, clock.function());
  tracker.edit("Alpha", fieldsV1, fieldsV0, field);
  ASSERT_EQ(tracker.poll(lookupOf(fieldsV0), none).finished.size(), 1u);

  // The widgets draw from the shown copy, so the second edit builds on the first.
  tracker.edit("Alpha", fieldsV2, fieldsV0, field);
  const auto update = tracker.poll(lookupOf(fieldsV0), none);

  ASSERT_EQ(update.sends.size(), 1u);
  EXPECT_EQ(update.sends[0].second, fieldsV2);
  ASSERT_EQ(update.finished.size(), 1u);
  EXPECT_EQ(update.finished[0].before, fieldsV1);
  EXPECT_EQ(update.finished[0].after, fieldsV2);
}

TEST(SceneScriptsPanelTest, StructuralGateBlocksUntilTheOrderChanges)
{
  FakeClock clock;
  sceneScriptPanel::StructuralEditGate gate(500ms, clock.function());
  const Names before = { "Alpha", "Beta" };
  const Names after = { "Beta", "Alpha" };

  EXPECT_FALSE(gate.blocked(before));

  gate.begin(before);
  EXPECT_TRUE(gate.blocked(before));
  EXPECT_TRUE(gate.blocked(before));

  EXPECT_FALSE(gate.blocked(after));
  EXPECT_FALSE(gate.blocked(before));
}

TEST(SceneScriptsPanelTest, StructuralGateReleasesOnTimeoutAndOnClear)
{
  FakeClock clock;
  clock.advance(10s);
  sceneScriptPanel::StructuralEditGate gate(500ms, clock.function());
  const Names order = { "Alpha" };

  gate.begin(order);
  clock.advance(499ms);
  EXPECT_TRUE(gate.blocked(order));
  clock.advance(1ms);
  EXPECT_FALSE(gate.blocked(order));

  gate.begin(order);
  ASSERT_TRUE(gate.blocked(order));
  gate.clear();
  EXPECT_FALSE(gate.blocked(order));
}
