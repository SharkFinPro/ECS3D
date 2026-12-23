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
#include <ParticleLifetimeSystem.h>
#include <ScriptSystem.h>
#include <bindings/InputState.h>
#include <NetServer.h>
#include <Log.h>
#include <PlayerSlots.h>
#include <Replication.h>
#include <ServerStats.h>
#include <nlohmann/json.hpp>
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
    Log::error(LogCategory::server, "Discarded a message of type " + std::to_string(static_cast<int>(message.getType())) +
                        " from connection " + std::to_string(senderId) + ": not an authorized editor.");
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
      handleEditComponent(message);
      break;

    case net::MessageType::sceneEdit:
      handleSceneEdit(message);
      break;

    case net::MessageType::loadProject:
      handleLoadProject(message, senderId);
      break;

    case net::MessageType::projectRoot:
      handleProjectRoot(message);
      break;

    case net::MessageType::addAsset:
      handleAddAsset(message, senderId);
      break;

    case net::MessageType::renameAsset:
      handleRenameAsset(message);
      break;

    case net::MessageType::removeAsset:
      handleRemoveAsset(message);
      break;

    case net::MessageType::sceneControl:
      handleSceneControl(message);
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

    default: break;
  }
}

void ServerApp::handleHistoryStep(const net::Message& message, const int32_t senderId)
{
  const auto step = edits::unpackHistoryStep(message);
  if (!step)
  {
    Log::warn(LogCategory::server, "Discarded a malformed undo step from connection " + std::to_string(senderId));
    return;
  }

  const auto answer = [this, &step, senderId] {
    if (m_editRefusal)
    {
      m_netServer->sendTo(senderId, edits::packHistoryRefusal(step->entryId, *m_editRefusal));
    }
  };

  m_editRefusal.reset();

  try
  {
    handleEditorMessage(step->inner, senderId);
  }
  catch (...)
  {
    m_editRefusal = "the server could not apply it";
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
    Log::warn(LogCategory::server, "Ignored a repeat join from connection " + std::to_string(senderId)
      + ": a connection joins once.");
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

  m_terrainStreamer.start(senderId, *m_terrainStore, terrainFocusFor(senderId));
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
      Log::warn(LogCategory::server, "Refused connection " + std::to_string(connId) + " a player slot: all "
        + std::to_string(maxPlayerSlot + 1) + " slots (0.." + std::to_string(maxPlayerSlot) + ") are held.");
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
    Log::warn(LogCategory::server, "Discarded a possessSlot from connection " + std::to_string(senderId)
      + ": not the authorized editor of an edit-mode server.");
    return;
  }

  const auto requested = replication::parsePossessSlot(message);
  if (!requested)
  {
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

    Log::info(LogCategory::server, "Bound " + connection + " to player slot " + std::to_string(*requested) + ".");

    if (outcome.previousSlot)
    {
      notifyPlayerLeft(*outcome.previousSlot);
    }

    notifyPlayerJoined(*requested);
  }
  else if (outcome.result == PossessResult::held)
  {
    Log::warn(LogCategory::server, "Refused " + connection + " player slot " + std::to_string(*requested)
      + ": another connection holds it.");
  }
  else if (outcome.result == PossessResult::outOfRange)
  {
    Log::warn(LogCategory::server, "Refused " + connection + " player slot " + std::to_string(*requested)
      + ": outside 0.." + std::to_string(maxPlayerSlot) + ".");
  }

  sendPlayerSlot(senderId);
}

void ServerApp::handleStatsSubscribe(const net::Message& message, const int32_t senderId)
{
  if (!mayReceiveServerStats(m_netServer->isEditor(senderId)))
  {
    if (m_statsSubscriptions.warnRefusalOnce(senderId))
    {
      Log::warn(LogCategory::server, "Refused a server statistics subscription from connection "
        + std::to_string(senderId) + ": not an authorized editor.");
    }

    return;
  }

  const auto subscribe = net::unpackStatsSubscribe(message);
  const auto connection = "Connection " + std::to_string(senderId);

  if (subscribe)
  {
    m_statsSubscriptions.subscribe(senderId);
    Log::info(LogCategory::server, connection + " subscribed to server statistics.");
  }
  else
  {
    m_statsSubscriptions.unsubscribe(senderId);
    Log::info(LogCategory::server, connection + " unsubscribed from server statistics.");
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
  m_joinNonces.erase(connId);
  m_slotlessConnections.erase(connId);
  m_joinedConnections.erase(connId);
  m_repeatJoinWarned.erase(connId);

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
    return;
  }

  // Applied only once the message is known to be well formed, so a malformed one leaves the slot exactly
  // as its last good message left it instead of half-updating it.
  InputState::setFocused(slot, payload->focused);
  InputState::setKeysPressed(slot, payload->keysPressed);

  if (payload->hasMouse)
  {
    InputState::setMouse(slot, payload->mouseX, payload->mouseY, payload->mouseDeltaX, payload->mouseDeltaY,
                         payload->scrollY, payload->buttons);
  }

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

void ServerApp::handleSceneControl(const net::Message& message)
{
  net::MessageReader reader(message);

  net::SceneControlOp op;
  try
  {
    op = reader.read<net::SceneControlOp>();
  }
  catch (const std::exception&)
  {
    return;
  }

  if (op == net::SceneControlOp::loadScene)
  {
    try
    {
      loadScene(reader.readString());
    }
    catch (const std::exception&)
    {
    }
    return;
  }

  if (op == net::SceneControlOp::start)
  {
    if (const auto reason = terrain::pendingUploadReason(*m_terrainStore))
    {
      Log::warn(LogCategory::server, *reason);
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
    Log::error(LogCategory::server, e.what());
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
    if (plan.captureTerrain)
    {
      m_terrainPlaySnapshot.capture(*m_terrainStore);
    }

    m_sceneManager->startScene();
  }

  if (plan.pauseScene)
  {
    m_sceneManager->pauseScene();
  }

  if (plan.startScripts)
  {
    startSceneScripts(scene);
  }

  if (plan.stopScripts)
  {
    m_scriptSystem->stop(scene);
    discardScriptBuffers();
  }

  if (plan.resetScene)
  {
    m_sceneManager->resetScene();
  }

  if (plan.restoreTerrain)
  {
    restoreTerrainAfterStop();
  }

  // A fresh run or a stop drops contact history so the next tick doesn't fire spurious enter/exit events
  // against stale pairs.
  if (plan.resetCollisions)
  {
    m_collisionSystem->reset();
    m_particleLifetimeSystem->reset();
  }
}
