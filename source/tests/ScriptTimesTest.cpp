#include "ScriptSystemTestFixtures.h"

#include "Lane.h"
#include "ProfilerServerLane.h"
#include "RemoteStats.h"
#include "RemoteStatsSummary.h"
#include "ScriptTimes.h"
#include "ServerStatsFeed.h"
#include "StatsSummary.h"
#include "scenes/SceneAsset.h"

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace std::chrono_literals;

namespace {
  using namespace scriptSystemFixtures;

  // A clock that only moves when a fake callback says so, and counts how often it is read.
  struct FakeClock {
    ScriptTimes::Clock::time_point now{};
    int reads = 0;

    [[nodiscard]] ScriptTimes::NowFunction function()
    {
      return [this]
      {
        ++reads;
        return now;
      };
    }
  };

  class ScriptTimesTest : public ScriptSystemTest {
  protected:
    FakeClock clock;
    std::shared_ptr<ScriptTimes> times = std::make_shared<ScriptTimes>(clock.function());
    std::map<std::string, std::chrono::milliseconds> costs;

    void SetUp() override
    {
      times->setEnabled(true);
      scriptSystem.useTimes(times);
      state.updateHook = [this](const std::string& className) { clock.now += costs[className]; };
      state.startHook = [this](const std::string&, const std::string& className) { clock.now += costs[className]; };
    }

    [[nodiscard]] std::vector<ScriptClassTime> recorded() const
    {
      return times->since({}, 100);
    }
  };

  TEST_F(ScriptTimesTest, StartUpdatesAndCollisionsAreTimedPerClass)
  {
    const auto a = addScriptedObject("A", { "Mover", "Spinner" });
    const auto b = addScriptedObject("B", { "Mover" });
    costs = { { "Mover", 1ms }, { "Spinner", 5ms } };

    scriptSystem.start(manager());
    scriptSystem.variableUpdate(manager());
    scriptSystem.fixedUpdate(manager(), 0.02f);
    scriptSystem.dispatchCollisionEvent(manager(), a->getUUID(), b->getUUID(), CollisionEvent::enter);

    const auto result = recorded();
    ASSERT_EQ(result.size(), 2u);
    // Spinner: one object, four callbacks. Mover: two objects, four callbacks each.
    EXPECT_EQ(result[0].name, "Spinner");
    EXPECT_EQ(result[0].calls, 4u);
    EXPECT_EQ(result[0].nanos, 20'000'000u);
    EXPECT_EQ(result[1].name, "Mover");
    EXPECT_EQ(result[1].calls, 8u);
    EXPECT_EQ(result[1].nanos, 8'000'000u);
  }

  TEST_F(ScriptTimesTest, SceneScriptCallbacksAndSceneEventsAreTimed)
  {
    SceneAsset sceneAsset(uuids::uuid::from_string("77777777-7777-7777-7777-777777777777").value(), "Level",
                          scene.componentRegistry);
    ASSERT_TRUE(sceneAsset.addScript(std::make_shared<Script>("Rules")));
    costs = { { "Rules", 2ms } };
    state.sceneEventHook = [this](const SceneEventCall&) { clock.now += 2ms; };

    scriptSystem.start(sceneAsset);
    scriptSystem.variableUpdate(sceneAsset);
    scriptSystem.fixedUpdate(sceneAsset, 0.02f);

    const auto result = recorded();
    ASSERT_EQ(result.size(), 1u);
    // start, onSceneLoaded, variableUpdate and fixedUpdate.
    EXPECT_EQ(result[0].calls, 4u);
    EXPECT_EQ(result[0].nanos, 8'000'000u);
  }

  TEST_F(ScriptTimesTest, DisabledTimingReadsNoClockAndRecordsNothing)
  {
    addScriptedObject("A", { "Mover" });
    times->setEnabled(false);

    scriptSystem.start(manager());
    scriptSystem.fixedUpdate(manager(), 0.02f);

    EXPECT_EQ(clock.reads, 0);
    EXPECT_TRUE(recorded().empty());

    times->setEnabled(true);
    scriptSystem.fixedUpdate(manager(), 0.02f);
    EXPECT_EQ(clock.reads, 2);
    EXPECT_EQ(recorded().size(), 1u);
  }

  TEST_F(ScriptTimesTest, TheStatsLineListsTheFiveSlowestClassesAndStartsOverEachInterval)
  {
    addScriptedObject("A", { "Fast", "TieB", "TieA", "Slow", "Mid", "Least" });
    costs = { { "Fast", 2ms }, { "TieB", 4ms }, { "TieA", 4ms }, { "Slow", 20ms }, { "Mid", 6ms }, { "Least", 1ms } };

    profile::Lane lane("server", 8);
    StatsCounters counters;
    counters.objects = lane.counterId("objects");
    StatsCursor cursor;

    scriptSystem.fixedUpdate(manager(), 0.02f);
    costs.clear();
    scriptSystem.fixedUpdate(manager(), 0.02f);
    cursor.ticks = 2;

    const auto first = formatStatsLine(gatherStats(lane, counters, cursor, {}, times.get()));
    EXPECT_NE(first.find("| scripts by class (ms per tick): Slow 20.00, Mid 6.00, TieA 4.00, TieB 4.00, Fast 2.00 |"),
              std::string::npos) << first;
    EXPECT_EQ(first.find("Least"), std::string::npos) << first;

    costs = { { "Least", 8ms } };
    scriptSystem.fixedUpdate(manager(), 0.02f);
    cursor.ticks = 3;

    const auto second = formatStatsLine(gatherStats(lane, counters, cursor, {}, times.get()));
    EXPECT_NE(second.find("(ms per tick): Least 8.00, Fast 0.00"), std::string::npos) << second;

    cursor.ticks = 4;
    const auto idle = formatStatsLine(gatherStats(lane, counters, cursor, {}, times.get()));
    EXPECT_EQ(idle.find("scripts by class"), std::string::npos) << idle;
  }

  TEST_F(ScriptTimesTest, ASlowClassRanksFirstInTheEditorAfterTheWireRoundTrip)
  {
    addScriptedObject("A", { "Fast", "Slow" });
    costs = { { "Fast", 1ms }, { "Slow", 7ms } };

    profile::Lane lane("server", 8);
    StatsCounters counters;
    counters.objects = lane.counterId("objects");
    StatsFeedCursor cursor;
    StatsFeedInput input;
    input.scripts = times.get();

    net::RemoteStats remote;
    remote.subscribed();

    const auto send = [&]
    {
      auto stats = collectServerStats(lane, counters, cursor, input);
      stats.tickMicros = { 1000 };
      remote.apply(net::packServerStats(stats, true));
    };

    scriptSystem.fixedUpdate(manager(), 0.02f);
    send();
    costs["Slow"] = 3ms;
    scriptSystem.fixedUpdate(manager(), 0.02f);
    send();

    std::vector<ServerScriptRow> rows;
    for (const auto& script : net::summarizeScripts(remote, 1min, 5))
    {
      rows.push_back({ script.name, script.millisPerTick });
    }

    // Each message carries only its own interval: (start 7 + 7, then 3) ms over two ticks.
    EXPECT_EQ(profilerServerLane::describeScripts(rows), "Scripts by class (ms per tick): Slow 8.50, Fast 1.50");
    EXPECT_EQ(net::summarizeScripts(remote, 1min, 1).size(), 1u);
  }

  TEST_F(ScriptTimesTest, SkippedStatsLeaveNoBacklogForTheFirstMessage)
  {
    addScriptedObject("A", { "Mover" });
    costs = { { "Mover", 1ms } };
    scriptSystem.fixedUpdate(manager(), 0.02f);

    profile::Lane lane("server", 8);
    StatsCounters counters;
    counters.objects = lane.counterId("objects");
    StatsFeedCursor cursor;
    StatsFeedInput input;
    input.scripts = times.get();

    skipServerStats(lane, cursor, input);
    EXPECT_TRUE(collectServerStats(lane, counters, cursor, input).scripts.empty());

    scriptSystem.fixedUpdate(manager(), 0.02f);
    EXPECT_EQ(collectServerStats(lane, counters, cursor, input).scripts.size(), 1u);
  }

  TEST_F(ScriptTimesTest, LongClassNamesAreCutOnACharacterBoundary)
  {
    const std::string accent = "\xC3\xA9";
    const std::string name = std::string(maxScriptTimeNameBytes - 1, 'a') + accent + "tail";
    {
      const auto timing = times->measure(name);
    }

    const auto result = recorded();
    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].name, std::string(maxScriptTimeNameBytes - 1, 'a'));
  }
}
