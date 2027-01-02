#include "EditorApp.h"
#include <InspectorPanel.h>
#include <ProjectChecksum.h>
#include <ProjectPacker.h>
#include <SaveUI.h>
#include <AssetBroadcast.h>
#include <EditBroadcast.h>
#include <Replication.h>
#include <WireTypes.h>
#include <CursorLockReplication.h>
#include <PlayerSlots.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <terrain/TerrainReplication.h>
#include <terrain/TerrainStore.h>
#include <objects/ObjectManager.h>
#include <objects/Object.h>
#include <objects/components/Component.h>
#include <RingBufferSink.h>
#include <ServerLog.h>
#include <AudioPlayback.h>
#include <Log.h>
#include <NetClient.h>
#include <ProfileScope.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

void EditorApp::applyMessage(const net::Message& message)
{
  m_interpolator.beforeApply(message);

  switch (message.getType())
  {
    case net::MessageType::snapshot:
      handleSnapshot(message);
      break;

    case net::MessageType::stateDelta:
      handleStateDelta(message);
      break;

    case net::MessageType::terrainChunks:
      handleTerrainChunks(message);
      break;

    case net::MessageType::editComponent:
      handleEditComponent(message);
      break;

    case net::MessageType::sceneEdit:
      handleSceneEdit(message);
      break;

    case net::MessageType::objectSpawned:
      handleObjectSpawned(message);
      break;

    case net::MessageType::objectDestroyed:
      handleObjectDestroyed(message);
      break;

    case net::MessageType::objectComponentsChanged:
      handleObjectComponentsChanged(message);
      break;

    case net::MessageType::terrainPaletteAnswer:
      handleTerrainPaletteAnswer(message);
      break;

    default:
      applyStatusMessage(message);
      break;
  }
}

void EditorApp::applyStatusMessage(const net::Message& message)
{
  switch (message.getType())
  {
    case net::MessageType::editStatus:
      handleEditStatus(message);
      break;

    case net::MessageType::sceneStatus:
      handleSceneStatus(message);
      break;

    case net::MessageType::serverLog:
      handleServerLog(message);
      break;

    case net::MessageType::playerSlot:
      handlePlayerSlot(message);
      break;

    case net::MessageType::cursorLock:
      m_cursorWanted = replication::readCursorLock(message);
      break;

    case net::MessageType::addAsset:
    case net::MessageType::renameAsset:
    case net::MessageType::removeAsset:
    case net::MessageType::setModelSkeleton:
      handleAssetChange(message);
      break;

    case net::MessageType::historyRefused:
      handleHistoryRefused(message);
      break;

    case net::MessageType::serverStats:
      m_remoteStats.apply(message);
      break;

    case net::MessageType::projectChecksum:
      handleProjectChecksum(message);
      break;

    default:
      applyOtherMessage(message);
      break;
  }
}

void EditorApp::applyOtherMessage(const net::Message& message)
{
  if (message.getType() == net::MessageType::scenePreview)
  {
    handleScenePreview(message);
  }
  else if (message.getType() == net::MessageType::scriptFaults)
  {
    m_scriptFaults.receive(message);
  }
  else if (message.getType() == net::MessageType::objectIds)
  {
    m_objectIds.receive(message);
  }
  else if (message.getType() == net::MessageType::motionSegments)
  {
    if (const auto scene = m_sceneManager->getCurrentScene())
    {
      m_interpolator.receiveMotion(*scene->getObjectManager(), message, m_objectIds);
    }
  }
  else
  {
    m_audio->receive(message);
  }
}

void EditorApp::handleSnapshot(const net::Message& message)
{
  ECS3D_PROFILE_SCOPE("Snapshot apply");

  // Full state on join: rebuild the replicated scene from the packed project blob.
  const auto previousLoadId = m_projectPacker->getProjectLoadId();
  const auto heldPalettes = m_terrainPalettePending.hold(*m_terrainStore);
  const auto reconcilePalettes = [&] {
    for (const auto& terrainUuid : m_terrainPalettePending.reconcile(
           *m_terrainStore, heldPalettes, previousLoadId == m_projectPacker->getProjectLoadId()))
    {
      Log::warn(LogCategory::editor, "The server never answered a palette edit of terrain " +
                                       uuids::to_string(terrainUuid) + "; its palette replaced the local one.");
    }
  };

  try
  {
    m_projectPacker->unpack(message);
  }
  catch (...)
  {
    reconcilePalettes();
    throw;
  }

  reconcilePalettes();
  m_driftDetector.noteSnapshot();
  const bool snapshotIsCurrent = m_projectLoads.snapshotIsCurrent(m_projectPacker->getProjectLoadId());
  if (m_terrainSync.observeSnapshot(*m_terrainStore, m_projectPacker->getProjectLoadId()))
  {
    m_terrainBrush.clearAwaiting();
  }

  m_terrainBrush.dropAwaitingIfReplaced(m_terrainStore->find(m_terrainBrush.terrain()));

  checkSnapshotProject();

  if (snapshotIsCurrent)
  {
    dropStaleTerrainUploads();
  }

  const auto scene = m_sceneManager->getCurrentScene();
  logSnapshotApplied(message, scene);

  // The server re-snapshots after every terrain asset mutation and every edit it does not broadcast back, so
  // this is the rebroadcast such an undo/redo request is waiting on - see the in-flight gate on
  // requestUndo()/requestRedo().
  clearUndoRedoPending();

  if (m_historyScope.observe(scene ? std::optional(scene->getUUID()) : std::nullopt))
  {
    if (m_playHistory.current().canUndo() || m_playHistory.current().canRedo() || m_playHistory.hasStash())
    {
      Log::info(LogCategory::editor, "The active scene changed underneath the editor; undo history cleared.");
    }

    clearEditHistory();
  }
}

void EditorApp::handleTerrainChunks(const net::Message& message)
{
  const auto payload = terrain::unpackTerrainChunks(message);
  const terrain::ChunkHold* hold = nullptr;

  if (payload)
  {
    m_terrainBrush.dropAwaitingIfReplaced(m_terrainStore->find(m_terrainBrush.terrain()));
    m_terrainBrush.confirmChunks(*payload);
    hold = m_terrainBrush.holdFor(payload->terrain);
  }

  const auto outcome = payload ? m_terrainSync.apply(*m_terrainStore, *m_sceneManager, *payload, hold)
                               : m_terrainSync.apply(*m_terrainStore, *m_sceneManager, message, hold);

  for (const auto& line : outcome.log)
  {
    Log::write(line.level, LogCategory::editor, line.text);
  }

  if (outcome.request)
  {
    m_netClient->send(*outcome.request);
  }

  if (payload && m_terrainUndo.noteTerrainChunks(payload->terrain, m_undoRedoGate.blocked()))
  {
    clearUndoRedoPending();
  }
}

namespace {
  constexpr auto createdTerrainGrace = std::chrono::seconds(5);
}

// A terrain the server refused to create, or one a later snapshot dropped, is not in the store any more, and the server
// never expects its chunks. Only called for a snapshot that reflects the server's current project.
void EditorApp::dropStaleTerrainUploads()
{
  const auto now = std::chrono::steady_clock::now();
  std::erase_if(m_createdTerrains, [now](const auto& entry) { return now - entry.second > createdTerrainGrace; });

  const auto isRecent = [this](const uuids::uuid& uuid) { return m_createdTerrains.contains(uuid); };

  for (const auto& uuid : terrain::forgetUnknownTerrains(m_terrainUpload, *m_terrainStore, isRecent))
  {
    Log::warn(LogCategory::editor, "Dropped the pending upload of terrain " + uuids::to_string(uuid) +
                                     ": the server no longer has that terrain.");
  }
}

void EditorApp::checkSnapshotProject()
{
  const bool foreignLoad = m_projectLoads.observeSnapshot(m_projectPacker->getProjectLoadId());
  const bool foreignProject = m_projectIdentity.observeSnapshot(m_projectPacker->getProjectFingerprint());
  // After any editor's loadProject the server reports no fingerprint, so a second --host editor on the same
  // project is told to choose a folder; line endings that differ across machines also read as a mismatch.
  // Both only drop the save target.
  if (foreignLoad)
  {
    m_animatorPreview.reset();
  }

  if (foreignLoad && !m_terrainUpload.done())
  {
    m_terrainUpload.clear();
    Log::warn(LogCategory::editor, "Another editor loaded a project on the server, so this editor's pending terrain "
                                   "upload was dropped.");
  }

  if ((foreignLoad || foreignProject) && m_saveUI)
  {
    m_saveUI->forgetSaveTarget(foreignProject
      ? "The server holds a different (or editor-sent) project than this editor's --project '" + m_options.project + "'"
      : "Another editor loaded a different project on the server");
  }
}

void EditorApp::logSnapshotApplied(const net::Message& message, const std::shared_ptr<SceneAsset>& scene) const
{
  Log::info(LogCategory::editor, "Applied snapshot (" + std::to_string(message.size()) + " bytes). Current scene: "
    + (scene ? scene->getName() : "<none>") + " ("
    + std::to_string(scene ? scene->getObjectManager()->getAllObjects().size() : 0) + " objects).");
}

void EditorApp::handleStateDelta(const net::Message& message) const
{
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    m_interpolator.receive(*scene->getObjectManager(), message, m_objectIds);
  }
}

void EditorApp::handleEditComponent(const net::Message& message)
{
  // Another editor (or this one, echoed by the server) changed a component. Like the client, a missed
  // edit is logged rather than ignored, so a real desync stands out from the ordinary rebroadcast race.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    const auto result = replication::applyComponentEdit(*scene->getObjectManager(), message);
    replication::logMissedComponentEdit(result, message, LogCategory::editor);
  }

  // The rebroadcast a component-edit undo/redo request is waiting on - see the in-flight gate on
  // requestUndo()/requestRedo(). Any inbound editComponent releases it, not just the echo of this
  // editor's own request - including another editor's unrelated edit in a multi-editor session, which can
  // release the gate earlier than the request it was actually waiting on. Accepted: a stale second press
  // let through early is still caught by EditHistory's own validation against the live scene, the same
  // safety net a single-editor session relies on for every other refusal.
  if (m_undoRedoGate.noteReply())
  {
    clearUndoRedoPending();
  }
}

void EditorApp::handleAssetChange(const net::Message& message)
{
  replication::applyAssetBroadcast(*m_assetRegistry, *m_sceneManager, m_componentRegistry, message,
                                   LogCategory::editor);

  // A rebroadcast an asset undo/redo request is waiting on; a group is answered once per message.
  if (m_undoRedoGate.noteReply())
  {
    clearUndoRedoPending();
  }
}

void EditorApp::handleSceneEdit(const net::Message& message)
{
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyReplayedEdit(*scene, message, m_assetRegistry.get(), LogCategory::editor);
  }

  // The rebroadcast a structural undo/redo request is waiting on.
  clearUndoRedoPending();
}

void EditorApp::handleObjectSpawned(const net::Message& message) const
{
  // A script spawned an object at runtime; splice the packed object into the replicated scene.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyObjectSpawned(*scene->getObjectManager(), message);
  }
}

void EditorApp::handleObjectDestroyed(const net::Message& message) const
{
  // A script destroyed an object at runtime; drop it from the replicated scene.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyObjectDestroyed(*scene->getObjectManager(), message);
  }
}

void EditorApp::handleObjectComponentsChanged(const net::Message& message) const
{
  // A script added/removed a component on an object that already exists here; reconcile it in place.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyObjectComponentsChanged(*scene->getObjectManager(), message);
  }
}

void EditorApp::handleEditStatus(const net::Message& message)
{
  const auto editable = replication::parseEditStatus(message);
  if (!editable)
  {
    return;
  }

  // The server told us whether it's editable; a non-edit server makes the editor a read-only viewer.
  if (m_connectionTracker.isLost())
  {
    return;
  }

  m_serverEditable = *editable;
  m_connectionTracker.onEditStatus(m_serverEditable);

  if (!m_serverEditable)
  {
    logMessage("Info", "Connected to a non-edit server - the editor is read-only.");
  }
}

void EditorApp::handleSceneStatus(const net::Message& message)
{
  m_audio->receive(message);

  const auto status = replication::parseSceneStatus(message);
  if (!status)
  {
    return;
  }

  if (m_playHistory.observeStatus(*status))
  {
    clearUndoRedoPending();
  }

  m_sceneStatus = *status;
}

namespace {
  // Every message this editor has sent that edits the project.
  uint64_t editsSent(const net::TrafficTotals& totals)
  {
    uint64_t total = 0;
    for (std::size_t type = 0; type < net::messageTypeCount; ++type)
    {
      if (net::isMutationMessage(static_cast<net::MessageType>(type)))
      {
        total += totals.messages[type];
      }
    }

    return total;
  }
}

void EditorApp::handleProjectChecksum(const net::Message& message)
{
  // An edit of this editor's own is applied here before the server has it.
  m_driftDetector.noteEditsSent(editsSent(m_netClient->traffic().totalOut()));
  if (m_inspectorPanel->hasUnsentEdit())
  {
    m_driftDetector.noteUnsentEdit();
  }

  if (replication::observeProjectChecksum(m_driftDetector, message, *m_assetRegistry, *m_sceneManager))
  {
    Log::warn(LogCategory::editor, "This view's project differs from the server's; requesting a snapshot.");
    m_netClient->send(replication::buildSnapshotRequest());
  }
}

void EditorApp::handleServerLog(const net::Message& message) const
{
  const auto batch = net::unpackServerLog(message);

  // "[server]" distinguishes these from the editor's own logging in the same category (e.g. both sides
  // log under LogCategory::net) without collapsing every entry into one category and losing the level/
  // category filters the Console panel already offers.
  for (const auto& entry : batch.entries)
  {
    m_consoleSink->write(LogEntry{ entry.time, entry.level, entry.category, "[server] " + entry.message });
  }

  if (batch.dropped > 0)
  {
    m_consoleSink->write(LogEntry{ std::chrono::system_clock::now(), LogLevel::warn, LogCategory::server,
      "[server] " + std::to_string(batch.dropped) + " log entr"
      + (batch.dropped == 1 ? std::string("y") : std::string("ies"))
      + " were dropped before this batch (the server's outbound log queue overflowed)." });
  }
}

void EditorApp::handlePlayerSlot(const net::Message& message)
{
  // The server broadcasts every connection's slot; keep only the one tagged with our own nonce.
  const auto payload = replication::parsePlayerSlot(message);
  if (!payload || payload->nonce != m_joinNonce)
  {
    return;
  }

  const auto requested = m_requestedPlayerSlot;
  m_requestedPlayerSlot.reset();
  m_playerSlot = payload->slot;

  // No request pending: this is the join reply, which only records the slot.
  if (!requested)
  {
    return;
  }

  if (payload->slot != *requested)
  {
    Log::warn(LogCategory::editor, "The server did not grant player slot " + std::to_string(*requested)
      + "; still controlling player " + std::to_string(payload->slot) + ".");
    return;
  }

  // The new slot has no input yet, so send the current state on the next frame instead of waiting for a change.
  m_inputSent = false;

  const auto scene = m_sceneManager->getCurrentScene();
  const auto camera = scene ? findPlayerCamera(*scene->getObjectManager(), payload->slot) : std::nullopt;
  if (camera)
  {
    m_viewCameraObject = camera;
  }
  else
  {
    Log::info(LogCategory::editor, "Controlling player " + std::to_string(payload->slot)
      + ", which has no Camera; the view is unchanged.");
  }
}
