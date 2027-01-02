#include "ServerApp.h"
#include "ServerPolicy.h"
#include <assets/AssetRegistry.h>
#include <assets/ScriptClassAssets.h>
#include <ProjectChecksum.h>
#include <ProjectSerializer.h>
#include <ProjectPacker.h>
#include <Replication.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/Object.h>
#include <terrain/TerrainStore.h>
#include <terrain/TerrainStreamer.h>
#include <ProfileScope.h>
#include <ScriptSystem.h>
#include "StructuralChanges.h"
#include <bindings/BindingContext.h>
#include <NetServer.h>
#include <Log.h>
#include <RemoteLogSink.h>
#include <ServerLog.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <exception>
#include <string>
#include <unordered_set>
#include <vector>

namespace {
  std::string describeSnapshot(const std::size_t sceneCount, const std::size_t bytes, const SceneAsset* currentScene)
  {
    return std::to_string(sceneCount) + " scene(s), " + std::to_string(bytes) + " bytes, currentScene='"
      + (currentScene ? uuids::to_string(currentScene->getUUID()) : std::string{}) + "'.";
  }

  template <typename T>
  T saturatedTo(const uint64_t value)
  {
    return static_cast<T>(std::min<uint64_t>(value, std::numeric_limits<T>::max()));
  }
}

net::Message ServerApp::buildSnapshot(uint32_t& buildMicros)
{
  ECS3D_PROFILE_SCOPE("Snapshot");

  const auto buildStart = std::chrono::steady_clock::now();

  // Refresh each Script's field blob from its live C# instance so the snapshot carries current values.
  // This reaches into the script bridge, so guard it: a field-sync hiccup must NOT stop the snapshot
  // from going out (that would leave the client with no scene at all).
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    syncScripts(*scene);
  }

  // Run after the project is loaded or the scripts are recompiled, so the Script slot lists exactly the classes
  // the server can attach, whatever the project file lists.
  static_cast<void>(syncScriptAssets());

  // A terrain added, dropped or re-added here changes its volume without a restart of the join streams.
  const auto volumesBefore = terrain::captureVolumes(*m_terrainStore);
  m_terrainStore->reconcile(*m_assetRegistry);

  for (const auto& uuid : terrain::replacedVolumes(volumesBefore, *m_terrainStore))
  {
    m_terrainStreamer.restart(uuid, *m_terrainStore, terrainOriginFocus());
    m_terrainEcho.forgetTerrain(uuid);
  }

  // Binary snapshot: ProjectPacker writes the same project state ProjectSerializer::serialize would,
  // but tightly packed instead of JSON. ProjectSerializer stays the JSON path for file save/load.
  net::Message message(net::MessageType::snapshot);
  m_projectPacker->pack(message);

  buildMicros = saturatedTo<uint32_t>(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
    std::chrono::steady_clock::now() - buildStart).count()));
  return message;
}

bool ServerApp::syncScriptAssets() const
{
  try
  {
    return syncScriptClassAssets(*m_assetRegistry, m_scriptSystem->scriptClassNames());
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Script class assets were not registered: ") + e.what());
    return false;
  }
}

void ServerApp::syncScripts(SceneAsset& scene) const
{
  try
  {
    m_scriptSystem->attachAll(scene);
    m_scriptSystem->syncFieldsToData(scene);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server,
               std::string("Script attach/field sync failed, keeping last-known field values: ") + e.what());
  }
}

void ServerApp::broadcastSnapshot(const net::SnapshotReason reason)
{
  uint32_t buildMicros = 0;
  const auto message = buildSnapshot(buildMicros);

  Log::info(LogCategory::server, "Broadcasting snapshot: "
    + describeSnapshot(m_sceneManager->getScenes().size(), message.size(), m_sceneManager->getCurrentScene().get()));

  m_netServer->broadcast(message);
  // A snapshot rebuilds the view, which drops what a preview had shown on it.
  m_previewRequests.markAllDue();

  m_snapshotLog.record({reason, saturatedTo<uint32_t>(message.size()), buildMicros,
                        saturatedTo<uint16_t>(static_cast<uint64_t>(std::max(m_netServer->connectionCount(), 0))),
                        std::chrono::steady_clock::now()});

  broadcastSceneStatus();

  sendMotionSegments(std::vector<int32_t>(m_joinedConnections.begin(), m_joinedConnections.end()));
}

void ServerApp::sendMotionSegments(const std::vector<int32_t>& connections)
{
  // A stopped scene's objects are as they were authored.
  if (!scriptsLive())
  {
    return;
  }

  const auto segments = m_stateDeltaStream.buildMotionSegments(m_constantMotion.publishedSegments(),
                                                               m_simulationTick);
  if (segments)
  {
    m_netServer->sendToConnections(connections, *segments);
  }
}

void ServerApp::sendJoinReply(const int32_t connId)
{
  m_netServer->sendTo(connId, replication::buildEditStatus(m_options.editMode));
  sendSnapshotTo(connId, net::SnapshotReason::join);
  greetWithScriptFaults(connId);
}

void ServerApp::sendScriptFaults()
{
  m_scriptFaultFeed.publish(
    m_scriptSystem->currentFaults(), std::chrono::steady_clock::now(),
    std::vector<int32_t>(m_joinedConnections.begin(), m_joinedConnections.end()),
    [this](const int32_t connId) { return mayReadScriptFaultText(m_options.editMode, m_netServer->isEditor(connId)); },
    [this](const std::vector<int32_t>& connections, const net::Message& message)
    {
      m_netServer->sendToConnections(connections, message);
    });
}

void ServerApp::greetWithScriptFaults(const int32_t connId) const
{
  m_scriptFaultFeed.greet(
    connId,
    [this](const int32_t id) { return mayReadScriptFaultText(m_options.editMode, m_netServer->isEditor(id)); },
    [this](const std::vector<int32_t>& connections, const net::Message& message)
    {
      m_netServer->sendToConnections(connections, message);
    });
}

void ServerApp::sendSnapshotTo(const int32_t connId, const net::SnapshotReason reason)
{
  uint32_t buildMicros = 0;
  const auto message = buildSnapshot(buildMicros);

  Log::info(LogCategory::server, "Sending snapshot to connection " + std::to_string(connId) + ": "
    + describeSnapshot(m_sceneManager->getScenes().size(), message.size(), m_sceneManager->getCurrentScene().get()));

  m_netServer->sendTo(connId, message);
  m_previewRequests.markDue(connId);

  m_snapshotLog.record({reason, saturatedTo<uint32_t>(message.size()), buildMicros, 1,
                        std::chrono::steady_clock::now()});

  m_netServer->sendTo(connId, replication::buildSceneStatus(m_sceneManager->getSceneStatus()));

  if (!m_joinedConnections.contains(connId))
  {
    return;
  }

  if (const auto table = m_stateDeltaStream.objectIdTable())
  {
    m_netServer->sendTo(connId, *table);
  }

  sendMotionSegments({ connId });
}

void ServerApp::noteProjectEdit()
{
  m_checksumSchedule.noteEdit(std::chrono::steady_clock::now());
  m_previewRequests.markAllDue();
}

void ServerApp::sendProjectChecksumIfDue(const std::chrono::steady_clock::time_point now)
{
  if (!m_checksumSchedule.poll(now))
  {
    return;
  }

  ECS3D_PROFILE_SCOPE("Project checksum");

  const auto scope = checksumScopeFor(m_sceneManager->getSceneStatus());
  const auto hash = projectChecksum(*m_assetRegistry, *m_sceneManager, scope);
  m_netServer->broadcast(replication::buildProjectChecksum(scope, hash));
}

uint8_t ServerApp::serverStatsFlags() const
{
  uint8_t flags = 0;
#ifndef NDEBUG
  flags |= net::serverStatsFlags::debugBuild;
#endif
  if (m_options.editMode)
  {
    flags |= net::serverStatsFlags::editMode;
  }

  if (sceneRunning())
  {
    flags |= net::serverStatsFlags::sceneRunning;
  }

  return flags;
}

void ServerApp::sendServerStatsIfDue(const std::chrono::steady_clock::time_point now)
{
  if (now - m_lastStatsFeedTime < serverStatsPeriod)
  {
    return;
  }

  m_lastStatsFeedTime = now;

  StatsFeedInput input;
  input.net = {m_netServer->traffic().totalOut(), m_netServer->traffic().totalIn(), m_netServer->connectionCount(),
               &m_snapshotLog};
  input.now = now;
  input.scripts = m_scriptTimes.get();

  if (m_statsSubscriptions.empty())
  {
    skipServerStats(m_lane, m_statsFeedCursor, input);
    return;
  }

  ECS3D_PROFILE_SCOPE("Stats");

  input.editors = m_netServer->editorCount();
  input.flags = serverStatsFlags();

  // Both copies are packed before takeRecipients records which table each subscriber was sent, so a throw
  // leaves the subscriptions as they were.
  try
  {
    const auto stats = collectServerStats(m_lane, m_counters, m_statsFeedCursor, input);
    const auto withTable = net::packServerStats(stats, true);
    const auto withoutTable = net::packServerStats(stats, false);
    const auto recipients = m_statsSubscriptions.takeRecipients(stats.nodeTableEpoch);

    if (!recipients.withNodeTable.empty())
    {
      m_netServer->sendToConnections(recipients.withNodeTable, withTable);
    }

    if (!recipients.withoutNodeTable.empty())
    {
      m_netServer->sendToConnections(recipients.withoutNodeTable, withoutTable);
    }

    m_statsFeedFailing = false;
  }
  catch (const std::exception& e)
  {
    if (!m_statsFeedFailing)
    {
      Log::error(LogCategory::server, std::string("Server statistics were not sent: ") + e.what());
    }

    m_statsFeedFailing = true;
  }
}

void ServerApp::broadcastSceneStatus() const
{
  m_netServer->broadcast(replication::buildSceneStatus(m_sceneManager->getSceneStatus()));
}

void ServerApp::broadcastStateDelta()
{
  const auto scene = m_sceneManager->getCurrentScene();
  if (!scene)
  {
    return;
  }

  auto& objects = *scene->getObjectManager();
  // Ahead of the delta, which leaves out what views compute from the segments they end up with.
  const auto changed = scriptsLive() ? m_constantMotion.sync(objects, m_simulationTick)
                                     : std::vector<ObjectMotionSegment>{};
  const auto delta = m_stateDeltaStream.next(objects, m_sceneManager->getSceneStatus(),
                                             { m_simulationTick, m_fixedUpdateDt }, &m_constantMotion,
                                             m_animationSystem.needsClock(m_simulationTick));
  const auto segments = m_stateDeltaStream.buildMotionSegments(changed);

  const std::vector<int32_t> joined(m_joinedConnections.begin(), m_joinedConnections.end());

  // Ahead of the delta that uses them.
  if (const auto ids = m_stateDeltaStream.takeObjectIds())
  {
    m_netServer->sendToConnections(joined, *ids);
  }

  if (segments)
  {
    m_netServer->sendToConnections(joined, *segments);
  }

  if (delta)
  {
    m_netServer->sendToConnections(joined, *delta);
  }
}

void ServerApp::broadcastStructuralChanges() const
{
  const auto scene = m_sceneManager->getCurrentScene();

  const auto unannounced = replicateStructuralChanges(
    scene ? scene->getObjectManager().get() : nullptr,
    BindingContext::takeComponentEdits,
    BindingContext::takeMoves,
    [this]
    {
      auto spawned = BindingContext::takeSpawned();
      AnimationSystem::startSpawned(spawned, m_simulationTick);
      return spawned;
    },
    BindingContext::takeDestroyed,
    BindingContext::takeStructuralComponentChanges,
    [this](const net::Message& message) { m_netServer->broadcast(message); },
    [this](const std::vector<uuids::uuid>& spawned, const std::vector<uuids::uuid>& destroyed)
    {
      notifyObjectEvents(spawned, destroyed);
    });

  BindingContext::deferSpawnEvents(unannounced);
}

void ServerApp::sendCursorLocks()
{
  const auto scene = m_sceneManager->getCurrentScene();
  const auto wanting = scene ? BindingContext::resolveCursorLockSlots(*scene->getObjectManager())
                             : std::unordered_set<int32_t>{};

  const auto changes = m_cursorLocks.update(
    std::vector<int32_t>(m_joinedConnections.begin(), m_joinedConnections.end()),
    [this, &wanting](const int32_t connId)
    {
      const auto slot = m_playerSlots.slotOf(connId);
      return slot.has_value() && wanting.contains(*slot);
    });

  for (const auto& [connId, locked] : changes)
  {
    m_netServer->sendTo(connId, replication::buildCursorLock(locked));
  }
}

void ServerApp::sendPreloads(const std::vector<uuids::uuid>& clips, const std::vector<int32_t>& connections) const
{
  replicatePreloads(clips, connections, [this](const std::vector<int32_t>& to, const net::Message& message)
  {
    m_netServer->sendToConnections(to, message);
  });
}

void ServerApp::broadcastSounds() const
{
  replicateSounds(BindingContext::takeSounds(),
                  std::vector<int32_t>(m_joinedConnections.begin(), m_joinedConnections.end()),
                  [this](const int32_t slot)
                  {
                    return m_playerSlots.connectionOf(slot);
                  },
                  [this](const std::vector<int32_t>& connections, const net::Message& message)
                  {
                    m_netServer->sendToConnections(connections, message);
                  });
}

void ServerApp::forwardLogToEditors() const
{
  if (!m_remoteLogSink)
  {
    return;
  }

  // packServerLog itself never logs, and sendToEditors only does on the pathological oversized-message
  // case (handled by the next drain, not recursively here) - so this cannot feed back into an ever-growing
  // stream of "forwarded a log" entries about itself.
  forwardDrainedLog(*m_remoteLogSink, [this](const net::Message& message)
  {
    m_netServer->sendToEditors(message);
  });
}
