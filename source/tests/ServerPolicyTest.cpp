#include <gtest/gtest.h>

#include <ComponentRegistry.h>
#include <Protocol.h>
#include <RemoteLogSink.h>
#include <Replication.h>
#include <ServerLog.h>
#include <ServerPolicy.h>
#include <scenes/SceneAsset.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
  // Every MessageType is stated here, independently of isMutationMessage; the build sets no warning flags,
  // so the every-byte-value test below is what catches a type that drifts.
  // #lizard forgives
  [[nodiscard]] constexpr bool expectedMutation(const net::MessageType type)
  {
    switch (type)
    {
      case net::MessageType::editComponent:
      case net::MessageType::sceneEdit:
      case net::MessageType::sceneControl:
      case net::MessageType::loadProject:
      case net::MessageType::addAsset:
      case net::MessageType::renameAsset:
      case net::MessageType::removeAsset:
      case net::MessageType::terrainChunks:
      case net::MessageType::terrainEdit:
      case net::MessageType::projectRoot:
      case net::MessageType::historyStep:
      case net::MessageType::setModelSkeleton:
        return true;

      case net::MessageType::undefined:
      case net::MessageType::join:
      case net::MessageType::snapshot:
      case net::MessageType::stateDelta:
      case net::MessageType::inputState:
      case net::MessageType::editStatus:
      case net::MessageType::sceneStatus:
      case net::MessageType::objectSpawned:
      case net::MessageType::objectDestroyed:
      case net::MessageType::playerSlot:
      case net::MessageType::serverLog:
      case net::MessageType::objectComponentsChanged:
      case net::MessageType::possessSlot:
      case net::MessageType::statsSubscribe:
      case net::MessageType::serverStats:
      case net::MessageType::terrainPaletteAnswer:
      case net::MessageType::projectChecksum:
      case net::MessageType::snapshotRequest:
      case net::MessageType::historyRefused:
      case net::MessageType::playSound:
      case net::MessageType::previewSceneScript:
      case net::MessageType::scenePreview:
      case net::MessageType::preloadSounds:
        return false;
    }

    return false;
  }

  [[nodiscard]] std::string describe(const net::MessageType type, const bool editMode, const bool isEditor)
  {
    return "type=" + std::to_string(static_cast<int>(type)) + " editMode=" + std::to_string(editMode)
      + " isEditor=" + std::to_string(isEditor);
  }

  LogEntry logEntry(const std::string& message)
  {
    return LogEntry{ std::chrono::system_clock::now(), LogLevel::info, LogCategory::server, message };
  }

  struct ForwardedLog
  {
    std::vector<net::ServerLogBatch> sends;

    void operator()(const net::Message& message)
    {
      sends.push_back(net::unpackServerLog(message));
    }
  };

  [[nodiscard]] SceneControlPlan plan(const bool startScene = false, const bool pauseScene = false,
                                      const bool resetScene = false, const bool startScripts = false,
                                      const bool stopScripts = false, const bool resetCollisions = false,
                                      const bool captureTerrain = false, const bool restoreTerrain = false)
  {
    return SceneControlPlan{startScene,   pauseScene,     resetScene,    startScripts,
                            stopScripts,  resetCollisions, captureTerrain, restoreTerrain};
  }
}

TEST(ServerPolicyTest, PlanJoinAnswersAFirstJoinRegardlessOfWarnedFlag)
{
  EXPECT_EQ(planJoin(false, false), (JoinPlan{true, false}));
  EXPECT_EQ(planJoin(false, true), (JoinPlan{true, false}));
}

TEST(ServerPolicyTest, PlanJoinDropsARepeatAndWarnsOnlyOnce)
{
  EXPECT_EQ(planJoin(true, false), (JoinPlan{false, true}));
  EXPECT_EQ(planJoin(true, true), (JoinPlan{false, false}));
}

// ServerApp cannot be linked into the suite, so the two per-connection sets are stood in for by bools updated
// exactly as ServerApp::handleJoin updates them.
TEST(ServerPolicyTest, PlanJoinSequenceAnswersFirstWarnsSecondAndSilencesThird)
{
  bool joined = false;
  bool warned = false;
  std::vector<JoinPlan> seen;

  for (int i = 0; i < 3; ++i)
  {
    const auto joinPlan = planJoin(joined, warned);
    seen.push_back(joinPlan);

    if (joinPlan.warnRepeat)
    {
      warned = true;
    }

    if (joinPlan.answer)
    {
      joined = true;
    }
  }

  EXPECT_EQ(seen[0], (JoinPlan{true, false}));
  EXPECT_EQ(seen[1], (JoinPlan{false, true}));
  EXPECT_EQ(seen[2], (JoinPlan{false, false}));
}

TEST(ServerPolicyTest, MutationSetMatchesIndependentlyStatedExpectation)
{
  int mutations = 0;

  for (int value = 0; value <= std::numeric_limits<uint8_t>::max(); ++value)
  {
    const auto type = static_cast<net::MessageType>(value);
    EXPECT_EQ(net::isMutationMessage(type), expectedMutation(type)) << value;

    if (expectedMutation(type))
    {
      ++mutations;
    }
  }

  EXPECT_EQ(mutations, 12);
}

TEST(ServerPolicyTest, MutationsPassOnlyOnEditServerFromEditorConnection)
{
  for (int value = 0; value <= std::numeric_limits<uint8_t>::max(); ++value)
  {
    const auto type = static_cast<net::MessageType>(value);
    const bool isMutation = expectedMutation(type);

    for (const bool editMode : {false, true})
    {
      for (const bool isEditor : {false, true})
      {
        const bool expected = isMutation ? (editMode && isEditor) : true;
        EXPECT_EQ(isMutationAuthorized(type, editMode, isEditor), expected) << describe(type, editMode, isEditor);
      }
    }
  }
}

TEST(ServerPolicyTest, SnapshotRequestsPassOnlyOnAnEditServerFromAJoinedConnection)
{
  EXPECT_TRUE(isSnapshotRequestAllowed(true, true));
  EXPECT_FALSE(isSnapshotRequestAllowed(false, true));
  EXPECT_FALSE(isSnapshotRequestAllowed(true, false));
  EXPECT_FALSE(isSnapshotRequestAllowed(false, false));
}

TEST(ServerPolicyTest, NamedMutationTypes)
{
  for (const auto type : {net::MessageType::editComponent, net::MessageType::sceneEdit,
                          net::MessageType::sceneControl, net::MessageType::loadProject,
                          net::MessageType::addAsset, net::MessageType::renameAsset,
                          net::MessageType::removeAsset, net::MessageType::terrainChunks,
                          net::MessageType::terrainEdit, net::MessageType::projectRoot,
                          net::MessageType::historyStep, net::MessageType::setModelSkeleton})
  {
    EXPECT_TRUE(isMutationAuthorized(type, true, true)) << static_cast<int>(type);
    EXPECT_FALSE(isMutationAuthorized(type, true, false)) << static_cast<int>(type);
    EXPECT_FALSE(isMutationAuthorized(type, false, true)) << static_cast<int>(type);
    EXPECT_FALSE(isMutationAuthorized(type, false, false)) << static_cast<int>(type);
  }
}

TEST(ServerPolicyTest, APreviewTakesAJoinedEditorOfAnEditServer)
{
  EXPECT_TRUE(mayPreviewSceneScript(true, true, true));
  EXPECT_FALSE(mayPreviewSceneScript(false, true, true));
  EXPECT_FALSE(mayPreviewSceneScript(true, false, true));
  EXPECT_FALSE(mayPreviewSceneScript(true, true, false));
}

TEST(ServerPolicyTest, OnlyAnEditorConnectionMayReceiveServerStats)
{
  EXPECT_TRUE(mayReceiveServerStats(true));
  EXPECT_FALSE(mayReceiveServerStats(false));
}

TEST(ServerPolicyTest, ServerStatsGoOutAtMostFourTimesASecond)
{
  EXPECT_EQ(serverStatsPeriod, std::chrono::milliseconds(250));
}

TEST(ServerPolicyTest, StatsSubscribeIsNotAMutationSoItPassesOnAnyServer)
{
  for (const bool editMode : {false, true})
  {
    for (const bool isEditor : {false, true})
    {
      EXPECT_TRUE(isMutationAuthorized(net::MessageType::statsSubscribe, editMode, isEditor));
    }
  }
}

TEST(ServerPolicyTest, NonMutationTypesAlwaysPass)
{
  EXPECT_TRUE(isMutationAuthorized(net::MessageType::join, false, false));
  EXPECT_TRUE(isMutationAuthorized(net::MessageType::inputState, false, false));
  EXPECT_TRUE(isMutationAuthorized(net::MessageType::inputState, true, false));
}

TEST(ServerPolicyTest, OnlyEditServerForwardsLogToEditors)
{
  static_assert(forwardsLogToEditors(true));
  static_assert(!forwardsLogToEditors(false));
  EXPECT_TRUE(forwardsLogToEditors(true));
  EXPECT_FALSE(forwardsLogToEditors(false));
}

TEST(ServerPolicyTest, ScriptsSeeThePausesTickOnlyWhilePaused)
{
  EXPECT_EQ(scriptTickFor(SceneStatus::paused, 30, 90), 30u);
  EXPECT_EQ(scriptTickFor(SceneStatus::paused, std::nullopt, 90), 90u);
  EXPECT_EQ(scriptTickFor(SceneStatus::running, 30, 90), 90u);
  EXPECT_EQ(scriptTickFor(SceneStatus::stopped, 30, 90), 90u);
}

TEST(ServerPolicyTest, StartFromStoppedStartsScriptsAndResetsCollisions)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::start, true), plan(true, false, false, true, false, true, true));
}

TEST(ServerPolicyTest, StartFromPausedResumesWithoutTouchingScriptsOrCollisions)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::start, false), plan(true));
}

TEST(ServerPolicyTest, PauseNeverTouchesScriptsOrCollisions)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::pause, false), plan(false, true));
}

TEST(ServerPolicyTest, PauseOnAStoppedSceneIsRefused)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::pause, true), plan());
}

TEST(ServerPolicyTest, StopFromRunningStopsScriptsResetsSceneAndCollisions)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::stop, false), plan(false, false, true, false, true, true, false, true));
}

TEST(ServerPolicyTest, StopFromStoppedDoesNothing)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::stop, true), plan());
}

TEST(ServerPolicyTest, OnlyAStartFromStoppedCapturesTerrainAndOnlyAStopRestoresIt)
{
  EXPECT_TRUE(planSceneControl(net::SceneControlOp::start, true).captureTerrain);
  EXPECT_FALSE(planSceneControl(net::SceneControlOp::start, false).captureTerrain);
  EXPECT_FALSE(planSceneControl(net::SceneControlOp::pause, false).captureTerrain);
  EXPECT_FALSE(planSceneControl(net::SceneControlOp::stop, false).captureTerrain);
  EXPECT_FALSE(planSceneControl(net::SceneControlOp::start, true).restoreTerrain);
  EXPECT_FALSE(planSceneControl(net::SceneControlOp::pause, false).restoreTerrain);
  EXPECT_FALSE(planSceneControl(net::SceneControlOp::stop, true).restoreTerrain);
  EXPECT_TRUE(planSceneControl(net::SceneControlOp::stop, false).restoreTerrain);
}

TEST(ServerPolicyTest, SwitchingScenesRestoresTerrainUnlessTheOutgoingSceneWasStopped)
{
  static_assert(restoreTerrainOnSceneSwitch(false));
  static_assert(!restoreTerrainOnSceneSwitch(true));
  EXPECT_TRUE(restoreTerrainOnSceneSwitch(false));
  EXPECT_FALSE(restoreTerrainOnSceneSwitch(true));
}

TEST(ServerPolicyTest, LoadSceneHasNoLifecyclePlan)
{
  EXPECT_EQ(planSceneControl(net::SceneControlOp::loadScene, true), plan());
  EXPECT_EQ(planSceneControl(net::SceneControlOp::loadScene, false), plan());
}

TEST(ServerPolicyTest, ScriptsArePolledOnlyForAStoppedSceneOnAnEditServer)
{
  EXPECT_TRUE(shouldPollScriptsWhileStopped(true, true, SceneStatus::stopped));
  EXPECT_FALSE(shouldPollScriptsWhileStopped(true, true, SceneStatus::running));
  EXPECT_FALSE(shouldPollScriptsWhileStopped(true, true, SceneStatus::paused));
  EXPECT_FALSE(shouldPollScriptsWhileStopped(false, true, SceneStatus::stopped));
  EXPECT_FALSE(shouldPollScriptsWhileStopped(true, false, SceneStatus::stopped));
}

TEST(ServerPolicy, SimulatesOnlyWhileAClientIsConnected)
{
  EXPECT_FALSE(shouldSimulate(0, false));
  EXPECT_TRUE(shouldSimulate(1, false));
  EXPECT_TRUE(shouldSimulate(8, false));
}

TEST(ServerPolicy, SimulateWhenEmptyKeepsAnEmptyServerTicking)
{
  EXPECT_TRUE(shouldSimulate(0, true));
  EXPECT_TRUE(shouldSimulate(1, true));
}

TEST(ServerPolicy, DedicatedServerKeepsRunningWithOrWithoutConnections)
{
  EXPECT_TRUE(shouldKeepRunning(false, false, false, 0));
  EXPECT_TRUE(shouldKeepRunning(false, false, true, 0));
  EXPECT_TRUE(shouldKeepRunning(false, false, true, 3));
}

TEST(ServerPolicy, ShutdownRequestStopsEveryServer)
{
  EXPECT_FALSE(shouldKeepRunning(true, false, false, 0));
  EXPECT_FALSE(shouldKeepRunning(true, false, true, 2));
  EXPECT_FALSE(shouldKeepRunning(true, true, false, 0));
  EXPECT_FALSE(shouldKeepRunning(true, true, true, 2));
}

TEST(ServerPolicy, EphemeralServerWaitsForItsFirstConnection)
{
  EXPECT_TRUE(shouldKeepRunning(false, true, false, 0));
}

TEST(ServerPolicy, EphemeralServerStopsAfterItsLastConnectionDrops)
{
  EXPECT_FALSE(shouldKeepRunning(false, true, true, 0));
  EXPECT_TRUE(shouldKeepRunning(false, true, true, 1));
  EXPECT_TRUE(shouldKeepRunning(false, true, true, 4));
}

namespace {
  struct DrainRecorder
  {
    std::vector<std::pair<int, int>> inbox;
    std::vector<int> disconnectQueue;
    std::vector<std::string> events;
    std::function<void(int)> onPoll;
    std::function<void()> onDrained;

    void drain()
    {
      drainInboxThenDisconnects<int>(
        [this] { return std::exchange(disconnectQueue, {}); },
        [this](int& message, int32_t& senderId)
        {
          if (inbox.empty())
          {
            if (onDrained)
            {
              std::exchange(onDrained, {})();
            }
            return false;
          }

          message = inbox.front().second;
          senderId = inbox.front().first;
          inbox.erase(inbox.begin());
          if (onPoll)
          {
            onPoll(message);
          }
          return true;
        },
        [this](const int message, const int32_t senderId)
        {
          events.push_back("message " + std::to_string(senderId) + ":" + std::to_string(message));
        },
        [this](const int32_t connId)
        {
          events.push_back("disconnect " + std::to_string(connId));
        });
    }
  };
}

TEST(ServerPolicy, ADisconnectIsHandledAfterTheMessagesQueuedBeforeIt)
{
  DrainRecorder net;
  net.inbox = { { 5, 1 }, { 6, 2 } };
  net.disconnectQueue = { 5 };

  net.drain();

  EXPECT_EQ(net.events, (std::vector<std::string>{ "message 5:1", "message 6:2", "disconnect 5" }));
}

TEST(ServerPolicy, ADisconnectQueuedDuringTheDrainWaitsForTheNextRoundAfterItsLastMessage)
{
  DrainRecorder net;
  net.inbox = { { 4, 1 } };
  net.onPoll = [&net](const int message)
  {
    if (message == 1)
    {
      net.inbox.push_back({ 5, 2 });
      net.disconnectQueue.push_back(5);
    }
  };

  net.drain();
  EXPECT_EQ(net.events, (std::vector<std::string>{ "message 4:1", "message 5:2" }));

  net.events.clear();
  net.drain();
  EXPECT_EQ(net.events, (std::vector<std::string>{ "disconnect 5" }));
}

TEST(ServerPolicy, ALastMessageAndItsDisconnectArrivingAfterTheDrainAreHandledTogetherNextRound)
{
  DrainRecorder net;
  net.onDrained = [&net]
  {
    net.inbox.push_back({ 5, 9 });
    net.disconnectQueue.push_back(5);
  };

  net.drain();
  EXPECT_TRUE(net.events.empty());

  net.drain();
  EXPECT_EQ(net.events, (std::vector<std::string>{ "message 5:9", "disconnect 5" }));
}

TEST(ServerPolicy, ComponentEditRefusalResyncsOnlyAHalfWrittenComponent)
{
  using replication::ComponentEditResult;

  EXPECT_FALSE(componentEditRefusalNeedsResync(ComponentEditResult::applied));
  EXPECT_FALSE(componentEditRefusalNeedsResync(ComponentEditResult::malformedPayload));
  EXPECT_TRUE(componentEditRefusalNeedsResync(ComponentEditResult::partiallyApplied));
  EXPECT_FALSE(componentEditRefusalNeedsResync(ComponentEditResult::unknownObject));
  EXPECT_FALSE(componentEditRefusalNeedsResync(ComponentEditResult::unknownComponent));
}

TEST(ServerPolicy, SceneEditRefusalResyncsEverythingButPredictableRefusals)
{
  using replication::SceneEditResult;

  EXPECT_TRUE(sceneEditRefusalNeedsResync(SceneEditResult::applied));
  EXPECT_FALSE(sceneEditRefusalNeedsResync(SceneEditResult::malformedEdit));
  EXPECT_TRUE(sceneEditRefusalNeedsResync(SceneEditResult::unknownObject));
  EXPECT_TRUE(sceneEditRefusalNeedsResync(SceneEditResult::unknownComponent));
  EXPECT_TRUE(sceneEditRefusalNeedsResync(SceneEditResult::unknownAsset));
  EXPECT_FALSE(sceneEditRefusalNeedsResync(SceneEditResult::rejected));
  EXPECT_TRUE(sceneEditRefusalNeedsResync(SceneEditResult::failed));
}

TEST(ServerPolicy, LogForwardingSendsNothingForAnEmptySink)
{
  RemoteLogSink sink;
  ForwardedLog forwarded;

  forwardDrainedLog(sink, forwarded);
  EXPECT_TRUE(forwarded.sends.empty());

  sink.write(logEntry("hello"));
  forwardDrainedLog(sink, forwarded);

  ASSERT_EQ(forwarded.sends.size(), 1u);
  ASSERT_EQ(forwarded.sends[0].entries.size(), 1u);
  EXPECT_EQ(forwarded.sends[0].entries[0].message, "hello");
  EXPECT_EQ(forwarded.sends[0].dropped, 0u);

  forwardDrainedLog(sink, forwarded);
  EXPECT_EQ(forwarded.sends.size(), 1u);
}

TEST(ServerPolicy, LogForwardingCarriesTheEvictionCount)
{
  // An eviction always leaves the queue full, so a batch never has a dropped count without entries.
  RemoteLogSink sink(3);
  for (int i = 0; i < 5; ++i)
  {
    sink.write(logEntry("line " + std::to_string(i)));
  }

  ForwardedLog forwarded;
  forwardDrainedLog(sink, forwarded);

  ASSERT_EQ(forwarded.sends.size(), 1u);
  EXPECT_EQ(forwarded.sends[0].dropped, 2u);
  ASSERT_EQ(forwarded.sends[0].entries.size(), 3u);
  EXPECT_EQ(forwarded.sends[0].entries.front().message, "line 2");

  forwardDrainedLog(sink, forwarded);
  EXPECT_EQ(forwarded.sends.size(), 1u);
}

TEST(ServerPolicy, LogForwardingCapsEntriesPerCall)
{
  constexpr std::size_t extra = 50;
  RemoteLogSink sink(1000);
  for (std::size_t i = 0; i < maxLogEntriesPerBatch + extra; ++i)
  {
    sink.write(logEntry("line " + std::to_string(i)));
  }

  ForwardedLog forwarded;
  forwardDrainedLog(sink, forwarded);

  ASSERT_EQ(forwarded.sends.size(), 1u);
  EXPECT_EQ(forwarded.sends[0].entries.size(), maxLogEntriesPerBatch);
  EXPECT_EQ(forwarded.sends[0].entries.front().message, "line 0");

  forwardDrainedLog(sink, forwarded);

  ASSERT_EQ(forwarded.sends.size(), 2u);
  EXPECT_EQ(forwarded.sends[1].entries.size(), extra);
  EXPECT_EQ(forwarded.sends[1].entries.front().message, "line " + std::to_string(maxLogEntriesPerBatch));
  EXPECT_EQ(forwarded.sends[1].entries.back().message, "line " + std::to_string(maxLogEntriesPerBatch + extra - 1));
}

TEST(ServerPolicy, LogForwardingCapsBytesPerCall)
{
  // Forty 8 KiB entries are 320 KiB, past the 256 KiB cap while staying under the entry cap.
  constexpr std::size_t entryCount = 40;
  constexpr std::size_t messageBytes = 8 * 1024;
  // RemoteLogSink::drain charges each entry its message size plus 32 bytes of wire overhead (8224 here).
  RemoteLogSink sink(100);
  for (std::size_t i = 0; i < entryCount; ++i)
  {
    sink.write(logEntry(std::string(messageBytes, static_cast<char>('a' + i % 26))));
  }

  ForwardedLog forwarded;
  forwardDrainedLog(sink, forwarded);

  ASSERT_EQ(forwarded.sends.size(), 1u);
  const auto first = forwarded.sends[0].entries.size();
  // floor(256 KiB / 8224): spelled out so a changed cap fails here instead of moving the expectation with it.
  EXPECT_EQ(first, 31u);
  EXPECT_LT(first, entryCount);

  forwardDrainedLog(sink, forwarded);

  ASSERT_EQ(forwarded.sends.size(), 2u);
  EXPECT_EQ(first + forwarded.sends[1].entries.size(), entryCount);
}

TEST(ServerPolicy, ATickedIterationClosesTheSampleAtOnce)
{
  EXPECT_TRUE(shouldCloseServerSample(true, 0.0, 0.02));
}

TEST(ServerPolicy, AnUntickedIterationBeforeOneFixedStepLeavesTheSampleOpen)
{
  EXPECT_FALSE(shouldCloseServerSample(false, 0.0, 0.02));
  EXPECT_FALSE(shouldCloseServerSample(false, 0.0199, 0.02));
}

TEST(ServerPolicy, AnUntickedIterationAtOrPastOneFixedStepClosesTheSample)
{
  EXPECT_TRUE(shouldCloseServerSample(false, 0.02, 0.02));
  EXPECT_TRUE(shouldCloseServerSample(false, 0.5, 0.02));
}

TEST(ServerPolicy, ATerrainEchoIsDueOnlyWhenSomethingIsPendingAndTheIntervalHasPassed)
{
  const auto interval = terrain::terrainEchoInterval;

  EXPECT_TRUE(terrainEchoDue(true, interval));
  EXPECT_TRUE(terrainEchoDue(true, interval + std::chrono::milliseconds(1)));
  EXPECT_FALSE(terrainEchoDue(true, interval - std::chrono::milliseconds(1)));
  EXPECT_FALSE(terrainEchoDue(true, std::chrono::milliseconds(0)));

  EXPECT_FALSE(terrainEchoDue(false, interval));
  EXPECT_FALSE(terrainEchoDue(false, std::chrono::seconds(10)));
}

TEST(ServerPolicy, DroppedStepCountIsWholeFixedStepsOnly)
{
  EXPECT_EQ(droppedStepCount(0.0f, 0.25f), 0);
  EXPECT_EQ(droppedStepCount(0.125f, 0.25f), 0);
  EXPECT_EQ(droppedStepCount(0.25f, 0.25f), 1);
  EXPECT_EQ(droppedStepCount(4.375f, 0.25f), 17);
}

TEST(ServerPolicy, ScriptRootChangesOnlyWhenARootIsRequestedThatDiffers)
{
  const std::filesystem::path current = "projects/first";

  EXPECT_FALSE(scriptRootChange(current, std::nullopt).has_value());
  EXPECT_FALSE(scriptRootChange(current, current).has_value());

  const auto changed = scriptRootChange(current, std::filesystem::path("projects/second"));
  ASSERT_TRUE(changed.has_value());
  EXPECT_EQ(*changed, std::filesystem::path("projects/second"));

  const auto cleared = scriptRootChange(current, std::filesystem::path());
  ASSERT_TRUE(cleared.has_value());
  EXPECT_TRUE(cleared->empty());
}

TEST(ServerPolicyTest, ProjectScriptRootIsAcceptedOnlyAbsoluteFromASpawnedServer)
{
  const auto absolute = std::filesystem::absolute("proj");

  EXPECT_TRUE(acceptsProjectScriptRoot(true, absolute));
  EXPECT_TRUE(acceptsProjectScriptRoot(true, std::filesystem::path()));
  EXPECT_FALSE(acceptsProjectScriptRoot(true, std::filesystem::path("proj")));
  EXPECT_FALSE(acceptsProjectScriptRoot(false, absolute));
}

TEST(ServerPolicyTest, ProjectRootIsAuthorizedOnlyForTheEditorOnAnEditServer)
{
  EXPECT_TRUE(isMutationAuthorized(net::MessageType::projectRoot, true, true));
  EXPECT_FALSE(isMutationAuthorized(net::MessageType::projectRoot, true, false));
  EXPECT_FALSE(isMutationAuthorized(net::MessageType::projectRoot, false, true));
  EXPECT_FALSE(isMutationAuthorized(net::MessageType::projectRoot, false, false));
}

TEST(ServerPolicyTest, AScriptRootAppliesNowOnlyWithoutALiveScene)
{
  EXPECT_TRUE(appliesScriptRootNow(false, SceneStatus::running));
  EXPECT_TRUE(appliesScriptRootNow(true, SceneStatus::stopped));
  EXPECT_FALSE(appliesScriptRootNow(true, SceneStatus::running));
  EXPECT_FALSE(appliesScriptRootNow(true, SceneStatus::paused));
}

TEST(ServerPolicyTest, ARequestedRootWaitsWhileTheSceneIsLiveAndAppliesWhenStopped)
{
  const std::filesystem::path current = "a";
  const std::optional<std::filesystem::path> requested = std::filesystem::path("b");

  EXPECT_EQ(planRequestedScriptRoot(current, std::nullopt, requested, false), (ScriptRootPlan{std::nullopt, requested}));
  EXPECT_EQ(planRequestedScriptRoot(current, std::nullopt, requested, true), (ScriptRootPlan{requested, std::nullopt}));
  EXPECT_EQ(planRequestedScriptRoot(current, std::filesystem::path("c"), requested, true),
            (ScriptRootPlan{requested, std::nullopt}));
}

TEST(ServerPolicyTest, ARequestedRootEqualToTheCurrentOneClearsAWaitingRoot)
{
  const std::filesystem::path current = "a";

  EXPECT_EQ(planRequestedScriptRoot(current, std::filesystem::path("b"), current, false), ScriptRootPlan{});
  EXPECT_EQ(planRequestedScriptRoot(current, std::filesystem::path("b"), current, true), ScriptRootPlan{});
  EXPECT_EQ(planRequestedScriptRoot(current, std::nullopt, std::filesystem::path("b"), false).pending,
            std::optional<std::filesystem::path>("b"));
}

TEST(ServerPolicyTest, ANewerRequestedRootReplacesTheWaitingOne)
{
  const std::optional<std::filesystem::path> newer = std::filesystem::path("c");

  EXPECT_EQ(planRequestedScriptRoot("a", std::filesystem::path("b"), newer, false), (ScriptRootPlan{std::nullopt, newer}));
}

TEST(ServerPolicyTest, NoRequestedRootChangesNothing)
{
  const std::optional<std::filesystem::path> waiting = std::filesystem::path("b");

  EXPECT_EQ(planRequestedScriptRoot("a", std::nullopt, std::nullopt, true), ScriptRootPlan{});
  EXPECT_EQ(planRequestedScriptRoot("a", waiting, std::nullopt, true), (ScriptRootPlan{std::nullopt, waiting}));
  EXPECT_EQ(planRequestedScriptRoot("a", waiting, std::nullopt, false), (ScriptRootPlan{std::nullopt, waiting}));
}

TEST(ServerPolicyTest, AWaitingRootIsAppliedOnceWhenTheSceneStopsThenCleared)
{
  const std::optional<std::filesystem::path> waiting = std::filesystem::path("b");

  EXPECT_EQ(planPendingScriptRoot("a", waiting, false), (ScriptRootPlan{std::nullopt, waiting}));
  EXPECT_EQ(planPendingScriptRoot("a", waiting, true), (ScriptRootPlan{waiting, std::nullopt}));
  EXPECT_EQ(planPendingScriptRoot("b", std::nullopt, true), ScriptRootPlan{});
}

TEST(ServerPolicyTest, AWaitingRootEqualToTheCurrentOneIsDroppedAtStop)
{
  EXPECT_EQ(planPendingScriptRoot("b", std::filesystem::path("b"), true), ScriptRootPlan{});
  EXPECT_EQ(planPendingScriptRoot("b", std::filesystem::path("b"), false).pending,
            std::optional<std::filesystem::path>("b"));
}

TEST(ServerPolicyTest, ControlStdinExcludesACommandLineToken)
{
  EXPECT_TRUE(hasTwoTokenSources(true, "abc"));
  EXPECT_FALSE(hasTwoTokenSources(true, ""));
  EXPECT_FALSE(hasTwoTokenSources(false, "abc"));
}

TEST(ServerPolicyTest, TheGeneratedTokenAnnouncementSaysHowToAttachAnEditor)
{
  EXPECT_EQ(generatedTokenAnnouncement("abc", 7000),
            "Generated edit token abc. Attach an editor with --host <host> --port <7000> --token abc.");
  EXPECT_EQ(generatedTokenAnnouncement("abc", 0),
            "Generated edit token abc. Attach an editor with --host <host> --port <chosen by the OS and logged at "
            "startup> --token abc.");
}

TEST(ServerPolicy, ScriptsAreTimedOnlyWhileSomethingReadsTheTimes)
{
  EXPECT_FALSE(shouldTimeScripts(0, false));
  EXPECT_TRUE(shouldTimeScripts(10, false));
  EXPECT_TRUE(shouldTimeScripts(0, true));
}

TEST(ServerPolicy, TheClockCountsDroppedStepsAndCarriesTheirRemainder)
{
  constexpr float step = 0.02f;
  float carry = 0.0f;

  EXPECT_EQ(clockStepCount(1, 0.0f, step, carry), 1u);
  EXPECT_EQ(clockStepCount(3, 0.35f, step, carry), 20u);
  EXPECT_EQ(clockStepCount(3, 0.035f, step, carry), 5u);
}

TEST(ServerPolicyTest, StopReturnsToThePlayedSceneOnlyWhenAnotherIsCurrentAndItStillExists)
{
  const auto registry = std::make_shared<ComponentRegistry>();
  const auto playedUUID = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();
  const auto otherUUID = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value();
  const auto played = std::make_shared<SceneAsset>(playedUUID, "Played", registry);
  const auto other = std::make_shared<SceneAsset>(otherUUID, "Other", registry);

  SceneManager scenes;
  scenes.addScene(played);
  scenes.addScene(other);
  scenes.loadScene(other);

  EXPECT_EQ(sceneToReturnTo(scenes, playedUUID), played);
  EXPECT_EQ(sceneToReturnTo(scenes, std::nullopt), nullptr);
  EXPECT_EQ(sceneToReturnTo(scenes, otherUUID), nullptr);

  ASSERT_TRUE(scenes.removeScene(playedUUID));
  EXPECT_EQ(sceneToReturnTo(scenes, playedUUID), nullptr);
}
