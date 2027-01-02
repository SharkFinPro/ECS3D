#include "ServerApp.h"
#include "ServerPolicy.h"
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <edits/HistoryWire.h>
#include <terrain/TerrainReplication.h>
#include <terrain/TerrainStore.h>
#include <objects/ObjectManager.h>
#include <objects/Object.h>
#include <objects/components/Component.h>
#include <CollisionSystem.h>
#include <KinematicMotion.h>
#include <ParticleLifetimeSystem.h>
#include <ScriptSystem.h>
#include <bindings/BindingContext.h>
#include <bindings/InputState.h>
#include <NetServer.h>
#include <Log.h>
#include <PlayerSlots.h>
#include <Replication.h>
#include <ServerStats.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

void ServerApp::handleClientMessage(const net::Message& message, const int32_t senderId)
{
  // A non-edit server is read-only: it serves snapshots/deltas to editors that connect to view it, but
  // never applies their edits. On an edit-mode server, a mutation is honored only from the connection the
  // transport authorized as Role::editor at the handshake - a connection that simply claims Role::player
  // (which needs no token) must not be able to reach the same handlers.
  if (!isMessageAuthorized(message, senderId))
  {
    reportBadMessage(senderId, "Discarded a message of type " + std::to_string(static_cast<int>(message.getType()))
      + ": not an authorized editor.", BadMessageSeverity::offense);
    return;
  }

  switch (message.getType())
  {
    case net::MessageType::join:
      handleJoin(message, senderId);
      break;

    case net::MessageType::inputState:
      handleInputState(message, senderId);
      break;

    case net::MessageType::possessSlot:
      handlePossessSlot(message, senderId);
      break;

    case net::MessageType::statsSubscribe:
      handleStatsSubscribe(message, senderId);
      break;

    case net::MessageType::snapshotRequest:
      handleSnapshotRequest(senderId);
      break;

    case net::MessageType::previewSceneScript:
      handlePreviewSceneScript(message, senderId);
      break;

    default:
      handleEditorMessage(message, senderId);
      break;
  }
}

void ServerApp::handleEditorMessage(const net::Message& message, const int32_t senderId)
{
  switch (message.getType())
  {
    case net::MessageType::editComponent:
      handleEditComponent(message, senderId);
      break;

    case net::MessageType::sceneEdit:
      handleSceneEdit(message, senderId);
      break;

    case net::MessageType::loadProject:
      handleLoadProject(message, senderId);
      break;

    case net::MessageType::projectRoot:
      handleProjectRoot(message, senderId);
      break;

    case net::MessageType::addAsset:
      handleAddAsset(message, senderId);
      break;

    case net::MessageType::renameAsset:
      handleRenameAsset(message, senderId);
      break;

    case net::MessageType::setModelSkeleton:
      handleSetModelSkeleton(message, senderId);
      break;

    case net::MessageType::removeAsset:
      handleRemoveAsset(message, senderId);
      break;

    case net::MessageType::sceneControl:
      handleSceneControl(message, senderId);
      break;

    case net::MessageType::terrainChunks:
      handleTerrainUpload(message, senderId);
      break;

    case net::MessageType::terrainEdit:
      handleTerrainEdit(message, senderId);
      break;

    case net::MessageType::historyStep:
      handleHistoryStep(message, senderId);
      break;

    default:
      reportBadMessage(senderId, "Ignored a message of unknown type "
        + std::to_string(static_cast<int>(message.getType())) + ".", BadMessageSeverity::offense);
      break;
  }
}

void ServerApp::handleHistoryStep(const net::Message& message, const int32_t senderId)
{
  const auto step = edits::unpackHistoryStep(message);
  if (!step)
  {
    reportBadMessage(senderId, "Discarded a malformed undo step.", BadMessageSeverity::offense);
    return;
  }

  const auto answer = [this, &step, senderId] {
    if (const auto& reason = m_editVerdict.refusal())
    {
      m_netServer->sendTo(senderId, edits::packHistoryRefusal(step->entryId, *reason));
    }
  };

  m_editVerdict.reset();

  try
  {
    handleEditorMessage(step->inner, senderId);
  }
  catch (...)
  {
    m_editVerdict.noteThrow();
    answer();
    throw;
  }

  answer();
}

bool ServerApp::isMessageAuthorized(const net::Message& message, const int32_t senderId) const
{
  return isMutationAuthorized(message.getType(), m_options.editMode, m_netServer->isEditor(senderId));
}

void ServerApp::handleJoin(const net::Message& message, const int32_t senderId)
{
  // A client joined: bind it to a player slot (so its input routes to that player), tell it whether this
  // server is editable, then send the full project/scene as a Snapshot to that connection alone - the others
  // already hold the state. A connection joins once; a repeat is ignored. Record that a connection has been
  // seen so an ephemeral server (exitWhenEmpty) can later exit when the last one drops.
  const auto plan = planJoin(m_joinedConnections.contains(senderId), m_repeatJoinWarned.contains(senderId));
  if (plan.warnRepeat)
  {
    m_repeatJoinWarned.insert(senderId);
    reportBadMessage(senderId, "Ignored a repeat join: a connection joins once.", BadMessageSeverity::refusal);
  }

  if (!plan.answer)
  {
    return;
  }

  m_joinedConnections.insert(senderId);
  m_hasConnected = true;
  assignPlayerSlot(senderId);

  // If the client tagged its join with a nonce (players and the editor do), tell it which slot it got so
  // it can render through that player's camera. The answer goes to that connection alone; the nonce lets the
  // client match it to its request.
  net::MessageReader reader(message);
  if (reader.remaining() >= sizeof(uint64_t))
  {
    m_joinNonces[senderId] = reader.read<uint64_t>();
    sendPlayerSlot(senderId);
  }

  sendJoinReply(senderId);
  // After the reply: its stopped status, if that is what it carries, makes a view forget its preloads.
  sendPreloads(BindingContext::getPreloads(), { senderId });

  m_terrainStreamer.start(senderId, *m_terrainStore, terrainFocusFor(senderId));
}

void ServerApp::handleSnapshotRequest(const int32_t senderId)
{
  const bool allowed = isSnapshotRequestAllowed(m_options.editMode, m_joinedConnections.contains(senderId));
  const auto plan = m_snapshotRequests.admit(senderId, allowed, std::chrono::steady_clock::now());
  if (plan.warnDrop)
  {
    reportBadMessage(senderId, "Dropped a snapshot request: one was answered moments ago.",
                     BadMessageSeverity::refusal);
  }

  if (plan.answer)
  {
    sendSnapshotTo(senderId, net::SnapshotReason::viewResync);
  }
}

std::optional<int32_t> ServerApp::assignPlayerSlot(const int32_t connId)
{
  if (const auto existing = m_playerSlots.slotOf(connId))
  {
    return existing;
  }

  const auto slot = m_playerSlots.assign(connId);
  if (!slot)
  {
    if (m_slotlessConnections.insert(connId).second)
    {
      reportBadMessage(connId, "Refused a player slot: all " + std::to_string(maxPlayerSlot + 1) + " slots (0.."
        + std::to_string(maxPlayerSlot) + ") are held.", BadMessageSeverity::refusal);
    }

    return std::nullopt;
  }

  m_slotlessConnections.erase(connId);
  Log::info(LogCategory::server, "Bound connection " + std::to_string(connId) + " to player slot " + std::to_string(*slot) + ".");
  notifyPlayerJoined(*slot);
  sendPlayerSlot(connId);
  return slot;
}

void ServerApp::sendPlayerSlot(const int32_t connId)
{
  const auto nonce = m_joinNonces.find(connId);
  const auto slot = m_playerSlots.slotOf(connId);
  if (nonce == m_joinNonces.end() || !slot)
  {
    return;
  }

  m_netServer->sendTo(connId, replication::buildPlayerSlot(nonce->second, *slot));
}

void ServerApp::handlePossessSlot(const net::Message& message, const int32_t senderId)
{
  // Not a mutation message (it changes no scene data), but held to the same bar: a non-edit server admits
  // any connection that claims Role::editor, and a player must not be able to move itself into someone
  // else's character.
  if (!m_options.editMode || !m_netServer->isEditor(senderId))
  {
    reportBadMessage(senderId, "Discarded a possessSlot: not the authorized editor of an edit-mode server.",
                     BadMessageSeverity::offense);
    return;
  }

  const auto requested = replication::parsePossessSlot(message);
  if (!requested)
  {
    reportBadMessage(senderId, "Discarded a malformed possessSlot.", BadMessageSeverity::offense);
    return;
  }

  const auto outcome = m_playerSlots.request(senderId, *requested);
  const std::string connection = "connection " + std::to_string(senderId);

  if (outcome.result == PossessResult::granted)
  {
    if (outcome.previousSlot)
    {
      InputState::removeSlot(*outcome.previousSlot);
    }

    if (m_infoLines.take(senderId))
    {
      Log::info(LogCategory::server, "Bound " + connection + " to player slot " + std::to_string(*requested) + ".");
    }

    if (outcome.previousSlot)
    {
      notifyPlayerLeft(*outcome.previousSlot);
    }

    notifyPlayerJoined(*requested);
  }
  else if (outcome.result == PossessResult::held)
  {
    reportBadMessage(senderId, "Refused player slot " + std::to_string(*requested)
      + ": another connection holds it.", BadMessageSeverity::refusal);
  }
  else if (outcome.result == PossessResult::outOfRange)
  {
    reportBadMessage(senderId, "Refused player slot " + std::to_string(*requested) + ": outside 0.."
      + std::to_string(maxPlayerSlot) + ".", BadMessageSeverity::offense);
  }

  sendPlayerSlot(senderId);
}

void ServerApp::handleStatsSubscribe(const net::Message& message, const int32_t senderId)
{
  if (!mayReceiveServerStats(m_netServer->isEditor(senderId)))
  {
    reportBadMessage(senderId, "Refused a server statistics subscription: not an authorized editor.",
                     BadMessageSeverity::offense);
    return;
  }

  const auto subscribe = net::unpackStatsSubscribe(message);
  const auto connection = "Connection " + std::to_string(senderId);

  const bool changed = subscribe != m_statsSubscriptions.isSubscribed(senderId);

  // A repeated subscribe still counts: it asks for the node table again.
  if (subscribe)
  {
    m_statsSubscriptions.subscribe(senderId);
  }
  else
  {
    m_statsSubscriptions.unsubscribe(senderId);
  }

  if (changed && m_infoLines.take(senderId))
  {
    Log::info(LogCategory::server, connection + (subscribe ? " subscribed to" : " unsubscribed from")
      + " server statistics.");
  }
}

void ServerApp::handleDisconnect(const int32_t connId)
{
  m_terrainStreamer.forget(connId);
  m_terrainEcho.forget(connId);
  if (m_lastPaletteRefusalStroke && m_lastPaletteRefusalStroke->first == connId)
  {
    m_lastPaletteRefusalStroke.reset();
  }
  dropTerrainUploadFrom(connId);
  m_statsSubscriptions.forget(connId);
  m_infoLines.forget(connId);
  m_joinNonces.erase(connId);
  m_slotlessConnections.erase(connId);
  m_joinedConnections.erase(connId);
  m_repeatJoinWarned.erase(connId);
  logBadMessageLines(m_badMessages.forget(connId, std::chrono::steady_clock::now()));
  m_snapshotRequests.forget(connId);
  m_previewRequests.forget(connId);
  m_cursorLocks.forget(connId);

  const auto slot = m_playerSlots.release(connId);
  if (!slot)
  {
    return;
  }

  InputState::removeSlot(*slot);

  Log::info(LogCategory::server, "Connection " + std::to_string(connId) + " dropped; freed player slot "
    + std::to_string(*slot) + ".");

  notifyPlayerLeft(*slot);
}

void ServerApp::handleInputState(const net::Message& message, const int32_t senderId)
{
  // The client's captured keyboard state, dropped into its player slot so two players don't clobber each
  // other. assignPlayerSlot is idempotent (the slot usually exists from the join), but bind on demand in
  // case input arrives first - done before the parse below so even a malformed message still binds the
  // connection to a slot.
  const auto assigned = assignPlayerSlot(senderId);
  if (!assigned)
  {
    return;
  }

  const int32_t slot = *assigned;

  // The parse itself (including the bound on the key count and the tolerance for a pre-mouse-block
  // client) lives in replication::parseInputState so it can be tested without booting the CLR; this is
  // left with just the slot routing and applying the result.
  const auto payload = replication::parseInputState(message);
  if (!payload.has_value())
  {
    reportBadMessage(senderId, "Discarded a malformed input state.", BadMessageSeverity::offense);
    return;
  }

  // Applied only once the message is known to be well formed, so a malformed one leaves the slot exactly
  // as its last good message left it instead of half-updating it.
  InputState::applyMessage(slot, *payload);

  if (payload->view)
  {
    // Validated here, where the connection's role is known, so the binding can trust what the slot holds.
    const auto scene = m_sceneManager->getCurrentScene();
    const std::string camera = scene
      ? permittedViewCamera(*scene->getObjectManager(), slot, payload->view->camera, m_netServer->isEditor(senderId))
      : std::string();

    InputState::setView(slot, { camera, payload->view->cursorX, payload->view->cursorY,
                                payload->view->width, payload->view->height });
  }
}

void ServerApp::handleSceneControl(const net::Message& message, const int32_t senderId)
{
  net::MessageReader reader(message);

  // A payload too short for its op or uuid throws, and drainNetwork reports it.
  const auto op = reader.read<net::SceneControlOp>();

  if (op > net::SceneControlOp::loadScene)
  {
    reportBadMessage(senderId, "Discarded a scene control of unknown operation "
      + std::to_string(static_cast<int>(op)) + ".", BadMessageSeverity::offense);
    return;
  }

  if (op == net::SceneControlOp::loadScene)
  {
    if (!loadScene(reader.readString()))
    {
      reportBadMessage(senderId, "Ignored a scene load: no such scene.", BadMessageSeverity::refusal);
      // The sender switched to it locally; if it was removed before the sender heard, only a snapshot undoes that.
      resyncRefusedEdit(net::SnapshotReason::editRefusedResync);
    }
    return;
  }

  if (op == net::SceneControlOp::start)
  {
    if (const auto reason = terrain::pendingUploadReason(*m_terrainStore))
    {
      reportBadMessage(senderId, *reason, BadMessageSeverity::refusal);
      return;
    }
  }

  const auto scene = m_sceneManager->getCurrentScene();
  if (!scene)
  {
    return;
  }

  const bool wasStopped = m_sceneManager->getSceneStatus() == SceneStatus::stopped;

  try
  {
    applySceneControl(op, *scene, wasStopped);
  }
  catch (const std::exception& e)
  {
    reportBadMessage(senderId, std::string("A scene control failed: ") + e.what(), BadMessageSeverity::offense);
  }

  // Stop resets transforms to their initial values and start/pause change the sim state; re-snapshot so
  // every view reflects it immediately.
  broadcastSnapshot(net::SnapshotReason::sceneControl);
}

void ServerApp::applySceneControl(const net::SceneControlOp op, SceneAsset& scene, const bool wasStopped)
{
  const auto plan = planSceneControl(op, wasStopped);

  if (plan.startScene)
  {
    // Here rather than at the next preview run, so a Play and Stop handled in one drain still ends them.
    endScenePreviews();

    if (plan.captureTerrain)
    {
      m_terrainPlaySnapshot.capture(*m_terrainStore);
    }

    m_sceneManager->startScene();

    // A platform dragged while paused is not to fling what stands on it.
    if (!wasStopped)
    {
      kinematicMotion::forgetWrites(*scene.getObjectManager());
    }
  }

  if (plan.pauseScene)
  {
    m_sceneManager->pauseScene();
  }

  if (plan.startScripts)
  {
    m_playedScene = scene.getUUID();
    // The snapshot that follows carries the started states, so they are not recorded.
    static_cast<void>(AnimationSystem::start(*scene.getObjectManager(), m_simulationTick));
    startSceneScripts(scene);
  }

  if (plan.stopScripts)
  {
    m_scriptSystem->stop(scene);
    discardScriptBuffers();
  }

  // After the scripts' start, which may move things.
  controlMotion(plan, wasStopped, *scene.getObjectManager());

  if (plan.resetScene)
  {
    m_sceneManager->resetScene();
    returnToPlayedScene();
  }

  if (plan.restoreTerrain)
  {
    restoreTerrainAfterStop();
  }

  // Nothing later in the same drain is to see the tick of the state left.
  setScriptTick(m_simulationTick);

  // A fresh run or a stop drops contact history so the next tick doesn't fire spurious enter/exit events
  // against stale pairs.
  if (plan.resetCollisions)
  {
    m_collisionSystem->reset();
    m_particleLifetimeSystem->reset();
  }
}

void ServerApp::controlMotion(const SceneControlPlan& plan, const bool wasStopped, const ObjectManager& objectManager)
{
  if (plan.startScene && wasStopped)
  {
    m_constantMotion.reset();
    m_animationSystem.reset();
  }
  else if (plan.startScene)
  {
    m_constantMotion.resume(m_simulationTick);
    // Nor are these, for the same reason.
    static_cast<void>(m_animationSystem.resume(objectManager, m_simulationTick));
  }

  if (plan.pauseScene)
  {
    m_constantMotion.pause(m_simulationTick);
    m_animationSystem.pause(m_simulationTick);
  }
}
