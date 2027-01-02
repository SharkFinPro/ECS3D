#include "ServerApp.h"
#include "CollisionEventFeed.h"
#include "DefaultProject.h"
#include "DefaultTerrain.h"
#include "ServerPolicy.h"
#include "ShutdownSignal.h"
#include <ComponentRegistry.h>
#include <ComponentRegistration.h>
#include <ProjectFingerprint.h>
#include <ProjectPaths.h>
#include <ProjectSerializer.h>
#include <ProjectPacker.h>
#include <assets/AssetRegistry.h>
#include <assets/PhysicsMaterial.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <terrain/TerrainBinding.h>
#include <terrain/TerrainFiles.h>
#include <terrain/TerrainStore.h>
#include <terrain/TerrainStreamFocus.h>
#include <objects/ObjectManager.h>
#include <objects/Object.h>
#include <objects/components/Animator.h>
#include <objects/components/Component.h>
#include <PhysicsSystem.h>
#include <FixedTimestep.h>
#include <ProfileScope.h>
#include <CollisionSystem.h>
#include <ParticleLifetimeSystem.h>
#include <queries/SceneQueries.h>
#include <ScriptSystem.h>
#include <ScriptTimes.h>
#include <ScriptDirectories.h>
#include <ScriptEngineFactory.h>
#include <bindings/InputState.h>
#include <bindings/BindingContext.h>
#include <NetServer.h>
#include <PortFile.h>
#include <ManagedServerTransport.h>
#include <ManagedHost.h>
#include <Log.h>
#include <NewUuid.h>
#include <RemoteLogSink.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

void ServerApp::buildScriptSystem()
{
  const auto scriptDirs = scripting::scriptDirectories(scripting::defaultUserScriptsDir, m_projectRoot);
  m_scriptSystem = std::make_shared<ScriptSystem>(makeScriptEngineFactory(m_host, scriptDirs, m_options.debugScripts),
                                                  scriptDirs);
  m_scriptSystem->useTimes(m_scriptTimes);
}

ServerApp::ServerApp(LaunchOptions options)
  : m_options(std::move(options)),
    m_host(std::make_shared<ManagedHost>()),
    m_componentRegistry(std::make_shared<ComponentRegistry>()),
    m_assetRegistry(std::make_shared<AssetRegistry>()),
    m_terrainStore(std::make_shared<terrain::TerrainStore>()),
    m_terrainBinder(std::make_shared<terrain::TerrainBinder>()),
    m_sceneManager(std::make_shared<SceneManager>()),
    m_scriptTimes(std::make_shared<ScriptTimes>()),
    m_lane("server", 512),
    m_previousTime(std::chrono::steady_clock::now())
{
  m_lane.trackScope(profile::internName("Server tick"), 512);
  m_counters.ticks = m_lane.counterId("ticks");
  m_counters.droppedSteps = m_lane.counterId("droppedSteps");
  m_counters.objects = m_lane.counterId("objects");
  m_sampleOpenedAt = m_previousTime;
  m_lastStatsTime = m_previousTime;

  // Boot the CLR from the net transport's runtimeconfig (ECS3DNet is linked by every app). The
  // ScriptBridge assembly is loaded on top of the same runtime by ScriptSystem.
  m_host->init("net/Transport");

  registerDataComponents(*m_componentRegistry);

  m_projectSerializer = std::make_shared<ProjectSerializer>(m_assetRegistry.get(), m_sceneManager.get(), m_componentRegistry);
  m_projectPacker = std::make_shared<ProjectPacker>(m_assetRegistry.get(), m_sceneManager.get(), m_componentRegistry,
                                                  m_terrainStore.get());
  m_collisionSystem = std::make_shared<CollisionSystem>();
  m_physicsMaterials = std::make_shared<PhysicsMaterialTable>();
  m_collisionSystem->setMaterialSources(m_physicsMaterials, m_terrainStore);
  m_particleLifetimeSystem = std::make_shared<ParticleLifetimeSystem>();
  m_netServer = std::make_shared<net::NetServer>(std::make_shared<net::ManagedServerTransport>(m_host));

  // Feeds forwardLogToEditors: the server is headless, so this is the only way a connected editor - local
  // or remote - sees anything the server (or a script running on it, via LogBindings) logs. Edit-mode
  // servers only; see forwardsLogToEditors.
  if (forwardsLogToEditors(m_options.editMode))
  {
    m_remoteLogSink = std::make_shared<RemoteLogSink>();
    Log::addSink(m_remoteLogSink);
  }

  // Scene queries live in sim, which scripting can't link; inject them into BindingContext so the World
  // query bindings can call them.
  BindingContext::setRaycast(&SceneQueries::raycast);
  BindingContext::setOverlapSphere(&SceneQueries::overlapSphere);
  BindingContext::setShapeQueries({ .raycastAll = &SceneQueries::raycastAll, .shapeCast = &SceneQueries::shapeCast,
                                    .overlapShape = &SceneQueries::overlapShape });
  BindingContext::setPlayerSlotsQuery([this] { return m_playerSlots.heldSlots(); });
  BindingContext::setSceneQuery([this](const std::string& name)
  {
    const auto scene = m_sceneManager->findSceneByName(name);
    return scene ? std::optional(scene->getUUID()) : std::nullopt;
  });

  // The World spawnPrefab binding resolves a prefab uuid to its body through the registry. Injected once:
  // loadProject reassigns the registry's contents, never the object.
  BindingContext::setAssetRegistry(m_assetRegistry.get());

  // A restarted server must read as a different project load to the editors attached to it.
  m_projectPacker->setProjectLoadId(newUuid());

  // Built once the project is located, since the project's own scripts compile with the built-in ones.
  if (!m_options.project.empty())
  {
    m_projectRoot = locateProject(m_options.project).root;
  }

  buildScriptSystem();

  // Compiling the user scripts is the slowest part of boot; doing it before listening keeps it off the
  // first editor's join, whose snapshot would otherwise wait on it. It touches no project data, so it runs
  // beside the project load, which is the other long step.
  auto warmUp = std::async(std::launch::async, [system = m_scriptSystem]
  {
    try
    {
      system->warmUp();
    }
    catch (const std::exception& e)
    {
      Log::error(LogCategory::server, std::string("Script runtime failed to initialize at startup: ") + e.what());
    }
  });

  loadStartupProject();
  warmUp.get();

  m_netServer->setPlayerLimits(m_options.playerLimits);
  m_netServer->setClientTimeout(m_options.clientTimeoutSeconds);
  m_netServer->setConnectionCaps(m_options.connectionCaps);
  m_netServer->start(m_options.port, m_options.bindAddress, m_options.editMode, m_options.authToken);
  reportBoundPort();

  startLoadedScene();
}

void ServerApp::reportBoundPort() const
{
  if (m_options.portFile.empty())
  {
    return;
  }

  if (!net::writePortFile(std::filesystem::path(m_options.portFile), m_netServer->port()))
  {
    Log::error(LogCategory::server, "Could not write the port file " + m_options.portFile + ".");
  }
}

void ServerApp::loadStartupProject()
{
  if (m_options.project.empty())
  {
    // No project file requested: run the built-in sample (Welcome and the demo scenes). It's generated in
    // code because the procedural scenes can't be a static file on disk.
    m_projectSerializer->deserialize(buildDefaultProject());
    m_terrainStore->reconcile(*m_assetRegistry);

    const auto generationStart = std::chrono::steady_clock::now();
    installDefaultTerrains(*m_terrainStore);
    const auto generationMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - generationStart).count();
    size_t chunkCount = 0;
    for (const auto& uuid : m_terrainStore->terrains())
    {
      chunkCount += m_terrainStore->find(uuid)->chunks().size();
    }
    Log::info(LogCategory::server, "Generated the built-in terrain: " + std::to_string(chunkCount) + " chunk(s) in "
      + std::to_string(generationMs) + " ms");
  }
  else
  {
    const auto location = locateProject(m_options.project);
    m_projectRoot = location.root;

    const bool loaded = m_projectSerializer->load(location.projectFile.string());
    if (loaded)
    {
      m_terrainStore->reconcile(*m_assetRegistry);

      if (m_projectRoot.empty())
      {
        if (std::ranges::any_of(m_assetRegistry->getAssets(),
                                [](const auto& item) { return item.second.type == AssetType::Terrain; }))
        {
          Log::warn(LogCategory::server, "Terrain files cannot be read without a project folder");
        }
      }
      else
      {
        const auto report = terrain::loadProjectTerrains(m_projectRoot, *m_assetRegistry, *m_terrainStore);

        // Gives every loaded chunk a revision above a view's 0, so a joiner applies what it is streamed.
        for (const auto& uuid : m_terrainStore->terrains())
        {
          m_terrainStore->stampAllChunks(uuid);
        }

        for (const auto& error : report.errors)
        {
          Log::warn(LogCategory::server, "Terrain not loaded: " + error);
        }

        if (report.loaded + report.missing + report.errors.size() > 0)
        {
          Log::info(LogCategory::server, "Loaded " + std::to_string(report.loaded) + " terrain(s) from "
            + pathToUtf8(m_projectRoot) + " (" + std::to_string(report.missing) + " not saved yet)");
        }
      }

      m_projectPacker->setProjectFingerprint(fingerprintProject(location.projectFile, location.root));
    }

    if (!loaded || !m_sceneManager->getCurrentScene())
    {
      Log::error(LogCategory::server, "No scene loaded from project '" + location.projectFile.string()
        + "' - the server will run but simulate nothing. Check the project path and working directory.");
    }
  }
}

void ServerApp::startLoadedScene()
{
  // An edit server waits for the editor's play; a play server has no one to press it.
  const bool autoStart = !m_options.editMode;
  if (autoStart)
  {
    m_sceneManager->startScene();
  }

  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    if (autoStart)
    {
      try
      {
        startSceneScripts(*scene);
      }
      catch (const std::exception& e)
      {
        Log::error(LogCategory::server, e.what());
      }

      m_constantMotion.reset();
      m_animationSystem.reset();
    }

    // The server is headless (no window), so announce that it's up - otherwise a running server looks
    // like it never started.
    Log::info(LogCategory::server, std::string(autoStart ? "Running" : "Loaded") + " scene '" + scene->getName()
      + "' (" + std::to_string(scene->getObjectManager()->getAllObjects().size()) + " objects) on port "
      + std::to_string(m_netServer->port()) + ".");
  }
}

ServerApp::~ServerApp()
{
  BindingContext::setPlayerSlotsQuery(nullptr);
  BindingContext::setSceneQuery(nullptr);

  if (m_netServer)
  {
    m_netServer->stop();
  }

  if (m_host)
  {
    m_host->shutdown();
  }
}

bool ServerApp::isActive() const
{
  return shouldKeepRunning(shutdownRequested(), m_options.exitWhenEmpty, m_hasConnected,
                           m_netServer->connectionCount());
}

void ServerApp::drainNetwork()
{
  ECS3D_PROFILE_SCOPE("Network in");

  drainInboxThenDisconnects<net::Message>(
    [this] { return m_netServer->takeDisconnected(); },
    [this](net::Message& message, int32_t& senderId) { return m_netServer->poll(message, senderId); },
    [this](const net::Message& message, const int32_t senderId)
    {
      if (m_badMessages.isCutOff(senderId))
      {
        return;
      }

      // A bad/malicious message (or a script-bridge hiccup while building a snapshot) must not take the
      // whole server down - that would look like "client connected, then nothing".
      try
      {
        handleClientMessage(message, senderId);
      }
      catch (const std::exception& e)
      {
        reportBadMessage(senderId, std::string("Failed to handle client message: ") + e.what(),
                         exceptionSeverity(e));
      }
    },
    [this](const int32_t connId)
    {
      // Release the player slot of any connection that dropped, so a departed player's input doesn't linger
      // and its slot is free for the next joiner.
      m_netServer->revokeEditor(connId);

      try
      {
        handleDisconnect(connId);
      }
      catch (const std::exception& e)
      {
        Log::error(LogCategory::server, std::string("Failed to handle disconnect: ") + e.what());
      }
    });

  if (m_resyncThrottle.takeOwed(std::chrono::steady_clock::now()))
  {
    try
    {
      flushEchoAndSnapshot(net::SnapshotReason::editRefusedResync);
    }
    catch (const std::exception& e)
    {
      Log::error(LogCategory::server, std::string("Failed to resync after refused edits: ") + e.what());
    }
  }
}

void ServerApp::reportBadMessage(const int32_t connId, const std::string& reason, const BadMessageSeverity severity)
{
  const auto verdict = m_badMessages.report(connId, reason, severity, std::chrono::steady_clock::now());
  logBadMessageLines(verdict.lines);

  if (verdict.disconnect)
  {
    m_netServer->disconnect(connId);
  }
}

void ServerApp::logBadMessageLines(const std::vector<std::string>& lines)
{
  for (const auto& line : lines)
  {
    Log::warn(LogCategory::server, line);
  }
}

void ServerApp::resyncRefusedEdit(const net::SnapshotReason reason)
{
  if (m_resyncThrottle.request(std::chrono::steady_clock::now()))
  {
    flushEchoAndSnapshot(reason);
  }
}

void ServerApp::flushEchoAndSnapshot(const net::SnapshotReason reason)
{
  // Chunks first, so a palette snapshot does not sit over indices the view does not have yet.
  flushTerrainEcho(std::chrono::steady_clock::now(), true);
  broadcastSnapshot(reason);
}

void ServerApp::run()
{
  // The runtime's boot may have replaced the handlers main installed; a signal that already arrived keeps the
  // default action main's handler restored, so a second one still ends the process.
  if (!shutdownRequested())
  {
    installShutdownSignalHandlers();
  }

  // Boot time before the loop must be neither replayed as ticks nor counted as dropped steps.
  m_previousTime = std::chrono::steady_clock::now();
  m_lastStatsTime = m_previousTime;
  m_lastStatsFeedTime = m_previousTime;
  m_lastTerrainPumpTime = m_previousTime;
  m_lastTerrainEchoTime = m_previousTime;
  m_lastTerrainEchoFailureLog = m_previousTime;

  m_lane.bindToThisThread();
  struct LaneUnbinder
  {
    ~LaneUnbinder() { profile::Lane::unbindThisThread(); }
  } unbinder;

  while (isActive())
  {
    if (!m_lane.sampleOpen())
    {
      m_sampleOpenedAt = std::chrono::steady_clock::now();
    }
    m_lane.beginSample();
    m_scriptTimes->setEnabled(shouldTimeScripts(m_options.statsIntervalSeconds, !m_statsSubscriptions.empty()));

    drainNetwork();

    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float>(now - m_previousTime).count();
    m_previousTime = now;

    // Caps how many ticks one real frame will replay. A stall (GC pause, breakpoint, OS scheduling
    // hiccup) banks real time in m_timeAccumulator; without a cap the next frame(s) would replay all of
    // it as a burst of full-speed ticks - e.g. a player holding a movement key would see it launched
    // across the whole stall's worth of distance the instant the stall clears. FixedTimestep::advance
    // drops anything past the cap instead of carrying it forward, so a stall of any length costs at most
    // this many ticks' worth of movement.
    constexpr int maxFixedStepsPerFrame = 3;

    // Time spent with no one connected is dropped rather than banked, so the first join doesn't replay it.
    const bool simulating = shouldSimulate(m_netServer->connectionCount(), m_options.simulateWhenEmpty);
    logSimulationChange(simulating);
    if (!simulating)
    {
      m_timeAccumulator = 0.0f;
    }

    const auto plan = FixedTimestep::advance(m_timeAccumulator, simulating ? dt : 0.0f, m_fixedUpdateDt,
                                             maxFixedStepsPerFrame);
    m_timeAccumulator = plan.remainingAccumulator;
    // Stopped, paused and dropped steps count too, so views can read the tick as a clock.
    m_simulationTick += clockStepCount(plan.steps, plan.droppedSeconds, m_fixedUpdateDt, m_clockCarry);

    // A step only counts as a tick when the scene runs; a stopped or paused one plans steps that do nothing.
    const bool running = sceneRunning();
    const int countedTicks = running ? plan.steps : 0;
    const int droppedSteps = droppedStepCount(plan.droppedSeconds, m_fixedUpdateDt);
    m_lane.addCounter(m_counters.ticks, countedTicks);
    m_lane.addCounter(m_counters.droppedSteps, droppedSteps);
    m_statsCursor.ticks += static_cast<uint64_t>(countedTicks);
    m_statsCursor.droppedSteps += static_cast<uint64_t>(droppedSteps);

    const auto runStep = [this, running](const uint64_t tick)
    {
      fixedUpdate(m_fixedUpdateDt, tick);

      // The tick's scripts have read this tick's mouse motion and presses, so consume them. With no scripts
      // running, nothing may be left to show up once play starts.
      InputState::clearMouseDeltas();
      if (running)
      {
        InputState::commitInputEdges();
      }
      else
      {
        InputState::discardInputEdges();
      }
    };

    const bool ticked = plan.steps > 0;
    for (int step = 0; step < plan.steps; ++step)
    {
      // The rest of the frame's steps would run in the scene being left.
      if (running && BindingContext::isSceneChangeRequested())
      {
        break;
      }

      // The counter already covers this frame's steps, so the last one is at it.
      const auto tick = m_simulationTick - static_cast<uint64_t>(plan.steps - 1 - step);
      if (running)
      {
        ECS3D_PROFILE_SCOPE("Server tick");
        runStep(tick);
      }
      else
      {
        runStep(tick);
      }
    }

    // What runs outside a step, until the next iteration's steps, is at the latest tick.
    setScriptTick(m_simulationTick);

    // Only stream a delta when the sim actually advanced. The server is headless (no vsync), so without
    // this guard the unbounded loop would flood every client with deltas and stall their drain loops.
    if (ticked)
    {
      ECS3D_PROFILE_SCOPE("Replication");

      // Replicate any runtime spawn/destroy the tick's scripts requested before the delta, so a client
      // has the object (or has dropped it) by the time the delta for this tick references it.
      {
        ECS3D_PROFILE_SCOPE("Structural");
        broadcastStructuralChanges();
      }

      // After the step's own changes, which belong to the scene being left.
      changeSceneIfRequested();

      {
        ECS3D_PROFILE_SCOPE("State delta");
        broadcastStateDelta();
      }
    }

    // Runs every iteration, ticked or not, and after any snapshot. Sounds queued while no connection has joined are
    // discarded here, not kept for a later joiner.
    // Ahead of the sounds, so a clip preloaded and played in one tick is preloaded first.
    sendPreloads(BindingContext::takeNewPreloads(), { m_joinedConnections.begin(), m_joinedConnections.end() });
    broadcastSounds();
    sendCursorLocks();

    sendScriptFaults();

    // On wall time, not on ticks: a stopped scene or a paused sim still streams terrain to a joiner.
    {
      ECS3D_PROFILE_SCOPE("Terrain stream");
      pumpTerrainStreams(now);
    }

    {
      ECS3D_PROFILE_SCOPE("Terrain echo");
      flushTerrainEcho(now);
    }

    // Every loop iteration rather than gated on `ticked`: a log line (e.g. a startup error) can happen
    // while the scene is stopped or paused, and an editor watching the Console shouldn't have to wait for
    // the sim to advance to see it.
    {
      ECS3D_PROFILE_SCOPE("Log forwarding");
      forwardLogToEditors();
    }

    {
      ECS3D_PROFILE_SCOPE("Script reload check");
      applyPendingScriptRoot();
      pollScriptChangesWhileStopped(dt);
    }

    // After the edits' own broadcasts, so an answer follows the edit it reflects.
    {
      ECS3D_PROFILE_SCOPE("Script preview");
      sendDuePreviews(std::chrono::steady_clock::now());
    }

    // After everything this iteration replicates, so the checksum is of what the views have been sent.
    sendProjectChecksumIfDue(now);

    logStatsIfDue(std::chrono::steady_clock::now());
    sendServerStatsIfDue(std::chrono::steady_clock::now());

    const double openSeconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - m_sampleOpenedAt).count();
    if (shouldCloseServerSample(ticked, openSeconds, m_fixedUpdateDt))
    {
      const auto currentScene = m_sceneManager->getCurrentScene();
      m_lane.addCounter(m_counters.objects,
                        currentScene ? static_cast<int64_t>(currentScene->getObjectManager()->getAllObjects().size()) : 0);
      m_lane.endSample(true);
    }

    // Don't busy-spin a core between ticks.
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  shutDown();
}

terrain::TerrainStreamer::FocusFor ServerApp::terrainFocusFor(const int32_t connId) const
{
  return [this, connId](const uuids::uuid& terrain, const terrain::TerrainDescription& description)
  {
    glm::vec3 world(0.0f);
    const auto scene = m_sceneManager->getCurrentScene();

    if (scene)
    {
      if (const auto slot = m_playerSlots.slotOf(connId))
      {
        world = terrain::playerPosition(*scene->getObjectManager(), *slot).value_or(world);
      }

      return terrain::streamFocus(*scene->getObjectManager(), terrain, world, description.voxelSize);
    }

    return world / description.voxelSize;
  };
}

void ServerApp::pumpTerrainStreams(const std::chrono::steady_clock::time_point now)
{
  if (now - m_lastTerrainPumpTime < std::chrono::duration<float>(m_fixedUpdateDt))
  {
    return;
  }

  m_lastTerrainPumpTime = now;

  try
  {
    const auto finished = m_terrainStreamer.pump(
      *m_terrainStore, [this](const int32_t connId, const net::Message& message) { m_netServer->sendTo(connId, message); });

    // While an upload is pending its chunks are requeued as they arrive, so streams finish and revive many times;
    // report only the streams that finish once the terrain is whole.
    if (!terrain::pendingUploadReason(*m_terrainStore))
    {
      for (const auto& done : finished)
      {
        Log::info(LogCategory::server, "Streamed " + std::to_string(done.chunks) + " terrain chunk(s) to connection "
          + std::to_string(done.connId));
      }
    }

    m_terrainPumpFailing = false;
    m_terrainPumpFailures = 0;
  }
  catch (const std::exception& e)
  {
    constexpr auto summaryPeriod = std::chrono::seconds(10);

    if (!m_terrainPumpFailing)
    {
      m_terrainPumpFailing = true;
      m_terrainPumpFailures = 0;
      m_lastTerrainFailureLog = now;
      Log::error(LogCategory::server, std::string("Terrain stream failed: ") + e.what());
      return;
    }

    ++m_terrainPumpFailures;
    m_lastTerrainPumpError = e.what();

    if (now - m_lastTerrainFailureLog >= summaryPeriod)
    {
      Log::error(LogCategory::server, "Terrain stream failed " + std::to_string(m_terrainPumpFailures)
        + " more time(s): " + m_lastTerrainPumpError);
      m_terrainPumpFailures = 0;
      m_lastTerrainFailureLog = now;
    }
  }
}

terrain::TerrainStreamer::FocusFor ServerApp::terrainOriginFocus()
{
  return [](const uuids::uuid&, const terrain::TerrainDescription&)
  {
    return glm::vec3(0.0f);
  };
}

void ServerApp::flushTerrainEcho(const std::chrono::steady_clock::time_point now, const bool force)
{
  if (!terrainEchoDue(m_terrainEcho.pending(), force ? terrain::terrainEchoInterval : now - m_lastTerrainEchoTime))
  {
    return;
  }

  m_lastTerrainEchoTime = now;

  std::vector<int32_t> connections(m_joinedConnections.begin(), m_joinedConnections.end());
  std::ranges::sort(connections);

  try
  {
    m_terrainEcho.flush(*m_terrainStore, connections,
                        [this](const int32_t connId, const net::Message& message) { m_netServer->sendTo(connId, message); });
  }
  catch (const std::exception& e)
  {
    constexpr auto summaryPeriod = std::chrono::seconds(10);

    ++m_terrainEchoFailures;

    if (m_terrainEchoFailures == 1 || now - m_lastTerrainEchoFailureLog >= summaryPeriod)
    {
      Log::error(LogCategory::server, "Terrain edit echo failed (" + std::to_string(m_terrainEchoFailures)
        + " time(s) since the last report): " + e.what());
      m_terrainEchoFailures = 0;
      m_lastTerrainEchoFailureLog = now;
    }
  }
}

void ServerApp::logStatsIfDue(const std::chrono::steady_clock::time_point now)
{
  if (m_options.statsIntervalSeconds <= 0 ||
      now - m_lastStatsTime < std::chrono::seconds(m_options.statsIntervalSeconds))
  {
    return;
  }

  m_lastStatsTime = now;

  ECS3D_PROFILE_SCOPE("Stats");

  const NetStatsSample traffic{m_netServer->traffic().totalOut(), m_netServer->traffic().totalIn(),
                               m_netServer->connectionCount(), &m_snapshotLog};
  const auto stats = gatherStats(m_lane, m_counters, m_statsCursor, traffic, m_scriptTimes.get());
  if (stats.ticks == 0)
  {
    if (!m_statsIdle || hasNetActivity(stats))
    {
      Log::info(LogCategory::server, idleStatsLine(stats));
    }
  }
  else
  {
    Log::info(LogCategory::server, formatStatsLine(stats));
  }

  m_statsIdle = stats.ticks == 0;
}

void ServerApp::shutDown()
{
  Log::info(LogCategory::server, shutdownRequested() ? "Shutdown requested - stopping the server."
                                                     : "No connections remain - stopping the server.");

  if (scriptsLive())
  {
    stopScriptsLogged(*m_sceneManager->getCurrentScene());
  }

  forwardLogToEditors();
}

void ServerApp::logSimulationChange(const bool simulating)
{
  if (simulating == m_simulating)
  {
    return;
  }

  m_simulating = simulating;
  Log::info(LogCategory::server, simulating ? "A client connected - simulation resumed."
                                            : "No clients connected - simulation paused until one joins.");
}

bool ServerApp::sceneRunning() const
{
  return m_sceneManager->getCurrentScene() && m_sceneManager->getSceneStatus() == SceneStatus::running;
}

bool ServerApp::scriptsLive() const
{
  return m_sceneManager->getCurrentScene() && m_sceneManager->getSceneStatus() != SceneStatus::stopped;
}

void ServerApp::pollScriptChangesWhileStopped(const float dt)
{
  const auto scene = m_sceneManager->getCurrentScene();
  if (!shouldPollScriptsWhileStopped(m_options.editMode, scene != nullptr, m_sceneManager->getSceneStatus()))
  {
    return;
  }

  try
  {
    if (m_scriptSystem->pollScriptChanges(*scene, dt))
    {
      broadcastSnapshot(net::SnapshotReason::scriptReload);
    }
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Script change check failed: ") + e.what());
  }
}

void ServerApp::startSceneScripts(SceneAsset& scene) const
{
  m_terrainBinder->bind(*m_terrainStore, *m_sceneManager);
  // The scene may have been paused until now.
  setScriptTick(m_simulationTick);

  // Ahead of the scripts, so what start() plays is not overwritten.
  recordAnimators(AnimationSystem::start(*scene.getObjectManager(), m_simulationTick));

  m_scriptSystem->start(scene);

  for (const auto slot : m_playerSlots.heldSlots())
  {
    m_scriptSystem->dispatchSceneEvent(scene, SceneEvent::playerJoined, nullptr, slot);
  }

  broadcastStructuralChanges();
}

void ServerApp::discardScriptBuffers(const std::unordered_set<uuids::uuid>& carried)
{
  // Whatever an unloading handler (or a stopping script) buffered names objects the stop rebuild is about to
  // replace, so replicating it next tick would describe objects that no longer exist.
  [[maybe_unused]] const auto moves = BindingContext::takeMoves();
  [[maybe_unused]] const auto spawned = BindingContext::takeSpawned();
  [[maybe_unused]] const auto destroyed = BindingContext::takeDestroyed();
  [[maybe_unused]] const auto componentEdits = BindingContext::takeComponentEdits();
  [[maybe_unused]] const auto componentChanges = BindingContext::takeStructuralComponentChanges();
  BindingContext::discardSounds();
  BindingContext::clearCursorLocks(carried);
  BindingContext::discardPreloads();
  [[maybe_unused]] const auto sceneChange = BindingContext::takeSceneChange();
}

void ServerApp::notifyPlayerJoined(const int32_t slot) const
{
  if (scriptsLive())
  {
    m_scriptSystem->dispatchSceneEvent(*m_sceneManager->getCurrentScene(), SceneEvent::playerJoined, nullptr, slot);
    broadcastStructuralChanges();
  }
}

void ServerApp::notifyPlayerLeft(const int32_t slot) const
{
  if (scriptsLive())
  {
    m_scriptSystem->dispatchSceneEvent(*m_sceneManager->getCurrentScene(), SceneEvent::playerLeft, nullptr, slot);
    broadcastStructuralChanges();
  }
}

// Does not flush: the caller is either broadcastStructuralChanges, where anything a handler buffers is
// replicated by a later round or the next call, or an edit path that flushes itself afterwards.
void ServerApp::notifyObjectEvents(const std::vector<uuids::uuid>& spawned,
                                   const std::vector<uuids::uuid>& destroyed) const
{
  if (!scriptsLive())
  {
    return;
  }

  const auto scene = m_sceneManager->getCurrentScene();
  for (const auto& uuid : spawned)
  {
    m_scriptSystem->dispatchSceneEvent(*scene, SceneEvent::objectSpawned, &uuid);
  }

  for (const auto& uuid : destroyed)
  {
    m_scriptSystem->dispatchSceneEvent(*scene, SceneEvent::objectDestroyed, &uuid);
  }
}

void ServerApp::fixedUpdate(const float dt, const uint64_t tick) const
{
  m_terrainBinder->bind(*m_terrainStore, *m_sceneManager);

  BindingContext::beginSoundTick();
  setScriptTick(tick);

  if (!sceneRunning())
  {
    return;
  }

  const auto scene = m_sceneManager->getCurrentScene();

  // The number crunching, in order: scripts read input (variableUpdate) then queue forces, physics
  // integrates, collisions resolve. variableUpdate runs before fixedUpdate so input-driven force is
  // applied the same tick (the server has no render frame to drive it separately).
  try
  {
    auto& objectManager = *scene->getObjectManager();

    stepMotion(objectManager, dt, tick);

    updateScripts(*scene, dt);

    {
      ECS3D_PROFILE_SCOPE("Physics");
      PhysicsSystem::fixedUpdate(objectManager, dt);
    }

    {
      ECS3D_PROFILE_SCOPE("Collisions");
      // After the scripts, so an asset changed this tick is the one solved with.
      m_physicsMaterials->refresh(*m_assetRegistry);
      m_collisionSystem->fixedUpdate(objectManager, dt);
    }

    // Script events for this tick, such as CollisionSystem's diffed pair lists. Done here
    // in the app (not as a library call) so sim stays independent of scripting - the collision system
    // produces plain uuid pairs and ScriptSystem consumes them.
    {
      ECS3D_PROFILE_SCOPE("Script events");
      dispatchCollisionEvents(objectManager);
      dispatchAnimationEvents(objectManager);
    }

    stepParticleLifetimes(objectManager, dt);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, e.what());
  }
}

void ServerApp::stepMotion(ObjectManager& objectManager, const float dt, const uint64_t tick) const
{
  {
    ECS3D_PROFILE_SCOPE("Constant motion");
    m_constantMotion.step(objectManager, tick, dt);
  }

  {
    ECS3D_PROFILE_SCOPE("Animation");
    recordAnimators(m_animationSystem.fixedUpdate(objectManager, *m_assetRegistry, tick, dt));
  }
}

void ServerApp::stepParticleLifetimes(ObjectManager& objectManager, const float dt) const
{
  ECS3D_PROFILE_SCOPE("Particle lifetime");
  for (const auto& uuid : m_particleLifetimeSystem->fixedUpdate(objectManager, *m_assetRegistry, dt))
  {
    BindingContext::recordDestroy(uuid);
  }
}

void ServerApp::setScriptTick(const uint64_t tick) const
{
  // Event handlers run while paused, and the time paused must not count as played.
  const bool paused = m_sceneManager->getSceneStatus() == SceneStatus::paused;
  BindingContext::setTick(paused ? m_animationSystem.pausedAt().value_or(tick) : tick);
}

void ServerApp::recordAnimators(const AnimationSystem::Changed& changed)
{
  for (const auto& [uuid, animator] : changed)
  {
    BindingContext::recordComponentEdit(uuid, animator);
  }
}

void ServerApp::dispatchAnimationEvents(ObjectManager& objectManager) const
{
  // No handler can reach the system, so the list holds still while they run.
  for (const auto& finished : m_animationSystem.finished())
  {
    // Asked at dispatch, after the scripts and the handlers before this one have had their say.
    if (AnimationSystem::stillFinished(objectManager, finished))
    {
      m_scriptSystem->dispatchAnimationFinished(objectManager, finished.object, finished.clipName);
    }
  }
}

void ServerApp::updateScripts(SceneAsset& scene, const float dt) const
{
  ECS3D_PROFILE_SCOPE("Scripts");

  {
    ECS3D_PROFILE_SCOPE("variableUpdate");
    m_scriptSystem->variableUpdate(scene);
  }

  {
    ECS3D_PROFILE_SCOPE("fixedUpdate");
    m_scriptSystem->fixedUpdate(scene, dt);
  }
}

void ServerApp::dispatchCollisionEvents(ObjectManager& objectManager) const
{
  const auto events = gatherCollisionEvents(*m_collisionSystem, *m_scriptSystem);

  // A collision pair notifies both of its objects (each learns of the other); ScriptSystem expands the
  // pair into both directions and skips any object that was destroyed.
  for (const auto& [pair, kind, contact] : events)
  {
    m_scriptSystem->dispatchCollisionEvent(objectManager, pair.a, pair.b, kind, contact ? &*contact : nullptr);
  }
}
