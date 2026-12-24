#include "ServerApp.h"
#include "ServerPolicy.h"
#include <ProjectPacker.h>
#include <ProjectPaths.h>
#include <Protocol.h>
#include <Replication.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <terrain/TerrainAddition.h>
#include <terrain/TerrainEdit.h>
#include <terrain/TerrainEditApply.h>
#include <terrain/TerrainPaletteAnswer.h>
#include <terrain/TerrainReplication.h>
#include <terrain/TerrainStore.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <CollisionSystem.h>
#include <ParticleLifetimeSystem.h>
#include <ScriptSystem.h>
#include <Log.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <chrono>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

void ServerApp::handleLoadProject(const net::Message& message, const int32_t senderId)
{
  // An editor opened a different project: stop the current scripts, swap the project in, restart,
  // and snapshot so every view rebuilds. The blob is sent (not a path) so it works off-machine too.
  Log::info(LogCategory::server, "Received loadProject (" + std::to_string(message.bytes().size()) + " bytes).");

  // Only a failed load needs this: the scene that survives it was running, so its scripts are restarted.
  const bool wasRunning = m_sceneManager->getSceneStatus() == SceneStatus::running;

  // Stop the current scripts before the scene is swapped out from under them.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    stopScriptsLogged(*scene);
  }

  // Before the unpack, so a failed one cannot leave the previous project's expectations for uuids both share.
  m_terrainStore->clearExpectations();
  m_terrainUploadWarned.clear();
  m_terrainRequestWarned.clear();
  m_terrainUploadOwners.clear();

  net::MessageReader reader(message);

  try
  {
    // Same packed shape as a snapshot: unpack clears + rebuilds the AssetRegistry/SceneManager and loads
    // the current scene. ProjectSerializer stays the JSON path for file save/load.
    m_projectPacker->unpack(reader);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Failed to load project from editor: ") + e.what());

    // unpack parses into locals and only swaps on failure-free completion, so a throw leaves the current
    // scene untouched - the same one whose scripts were just stopped. Restart them only if it was running.
    if (wasRunning)
    {
      if (const auto scene = m_sceneManager->getCurrentScene())
      {
        startScriptsLogged(*scene);
      }
    }

    return;
  }

  // Read after the unpack has committed, so a malformed root cannot fail a load that already happened.
  const bool rootPresent = reader.remaining() > 0;
  auto scriptRoot = replication::readProjectScriptRootOrIgnore(reader);
  acceptScriptRoot(scriptRoot, rootPresent);

  // The loaded project supersedes a root still waiting for the old scene to stop; a failed load keeps it.
  m_pendingScriptRoot.reset();

  m_terrainPlaySnapshot.clear();

  // The project is in; a failure here leaves terrain behind it, not the scene, so the load still finishes.
  resetTerrainForLoadedProject();
  m_terrainUploadOwners.claimExpected(*m_terrainStore, senderId);

  if (const auto newRoot = scriptRootChange(m_projectRoot, scriptRoot))
  {
    rebuildScriptsFromRoot(*newRoot, "the loaded project");
  }

  finishProjectLoad();
}

void ServerApp::acceptScriptRoot(std::optional<std::filesystem::path>& root, const bool rootPresent) const
{
  if (rootPresent && !root)
  {
    Log::warn(LogCategory::server, "The project root after the project was malformed and was ignored.");
  }

  if (root && !acceptsProjectScriptRoot(m_options.exitWhenEmpty, *root))
  {
    Log::warn(LogCategory::server, m_options.exitWhenEmpty
                                     ? "The project root was ignored: it is not an absolute path."
                                     : "The project root was ignored: this is not a server the editor spawned.");
    root.reset();
  }
}

void ServerApp::rebuildScriptsFromRoot(const std::filesystem::path& root, const std::string& forWhat)
{
  m_projectRoot = root;
  Log::info(LogCategory::server, m_projectRoot.empty()
                                   ? std::string("Project scripts now compile from built-in scripts only.")
                                   : "Project scripts now compile from " + pathToUtf8(m_projectRoot));

  buildScriptSystem();

  try
  {
    m_scriptSystem->warmUp();
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, "Script runtime failed to initialize for " + forWhat + ": " + e.what());
  }
}

void ServerApp::handleProjectRoot(const net::Message& message)
{
  net::MessageReader reader(message);
  auto root = replication::readProjectScriptRootOrIgnore(reader);
  acceptScriptRoot(root, true);

  const auto plan = planRequestedScriptRoot(
    m_projectRoot, m_pendingScriptRoot, root,
    appliesScriptRootNow(m_sceneManager->getCurrentScene() != nullptr, m_sceneManager->getSceneStatus()));

  if (plan.pending && plan.pending != m_pendingScriptRoot)
  {
    Log::info(LogCategory::server, "Project scripts will compile from the new project root once the scene stops.");
  }

  m_pendingScriptRoot = plan.pending;

  if (plan.applyNow)
  {
    applyScriptRoot(*plan.applyNow);
  }
}

void ServerApp::applyPendingScriptRoot()
{
  if (!m_pendingScriptRoot)
  {
    return;
  }

  const auto plan = planPendingScriptRoot(
    m_projectRoot, m_pendingScriptRoot,
    appliesScriptRootNow(m_sceneManager->getCurrentScene() != nullptr, m_sceneManager->getSceneStatus()));
  m_pendingScriptRoot = plan.pending;

  if (!plan.applyNow)
  {
    return;
  }

  try
  {
    applyScriptRoot(*plan.applyNow);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Applying the new project root failed: ") + e.what());
  }
}

void ServerApp::applyScriptRoot(const std::filesystem::path& root)
{
  // The old system's instances are detached before it is replaced.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    stopScriptsLogged(*scene);
  }

  rebuildScriptsFromRoot(root, "the new project root");
  broadcastSnapshot(net::SnapshotReason::scriptReload);
}

void ServerApp::resetTerrainForLoadedProject()
{
  // The echo's records describe the volumes about to be replaced.
  m_terrainEcho.clear();

  try
  {
    m_terrainStore->resetVolumes();

    // Every terrain, so a count of 0 also clears an expectation an earlier load left behind.
    for (const auto& uuid : m_terrainStore->terrains())
    {
      if (const auto* description = m_terrainStore->description(uuid))
      {
        m_terrainStore->expectChunks(uuid, description->chunkCount);
      }
    }

    // The volumes are empty now, so every stream ends here; where it started from no longer matters.
    for (const auto& uuid : m_terrainStore->terrains())
    {
      m_terrainStreamer.restart(uuid, *m_terrainStore, terrainOriginFocus());
    }
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Failed to reset terrain after loading the project: ") + e.what());
  }
}

void ServerApp::restoreTerrainAfterStop()
{
  try
  {
    const auto result = m_terrainPlaySnapshot.restore(*m_terrainStore);

    size_t total = 0;
    for (const auto& [uuid, coords] : result.terrains)
    {
      m_terrainStreamer.requeue(uuid, coords);
      total += coords.size();
    }

    if (total > 0)
    {
      Log::info(LogCategory::server, "Restored " + std::to_string(total) + " terrain chunk(s) after Stop");
    }

    if (result.failed > 0)
    {
      Log::warn(LogCategory::server,
                "Could not restore " + std::to_string(result.failed) + " terrain chunk(s): revisions exhausted");
    }
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Failed to restore terrain after Stop: ") + e.what());
  }
}

void ServerApp::dropTerrainUploadFrom(const int32_t connId)
{
  const auto dropped = m_terrainUploadOwners.drop(connId, *m_terrainStore);
  if (dropped.empty())
  {
    return;
  }

  Log::warn(LogCategory::server, "The editor uploading " + std::to_string(dropped.size()) + " terrain(s) disconnected"
    " (first: " + uuids::to_string(dropped.front()) + "); they stay incomplete until the project is opened again.");
}

void ServerApp::onTerrainCreated(const terrain::TerrainDescription& description, const int32_t senderId)
{
  m_terrainUploadWarned.erase(description.uuid);
  m_terrainEcho.forgetTerrain(description.uuid);
  m_terrainStreamer.restart(description.uuid, *m_terrainStore, terrainOriginFocus());

  if (description.chunkCount > 0)
  {
    m_terrainUploadOwners.claim(description.uuid, senderId);

    Log::info(LogCategory::server, "Created terrain " + uuids::to_string(description.uuid) + ": expecting "
      + std::to_string(description.chunkCount) + " chunk(s)");
  }
}

void ServerApp::handleTerrainChunkRequest(const terrain::TerrainChunksPayload& payload, const int32_t senderId)
{
  if (m_terrainStore->find(payload.terrain))
  {
    std::vector<terrain::ChunkCoord> coords;
    coords.reserve(payload.entries.size());
    for (const auto& entry : payload.entries)
    {
      coords.push_back(entry.coord);
    }

    m_terrainEcho.requestFull(payload.terrain, coords, senderId);
  }
  else if (m_terrainRequestWarned.insert(payload.terrain).second)
  {
    Log::warn(LogCategory::server, "Ignored a terrain chunk request for unknown terrain "
      + uuids::to_string(payload.terrain));
  }
}

void ServerApp::handleTerrainUpload(const net::Message& message, const int32_t senderId)
{
  const auto payload = terrain::unpackTerrainChunks(message);
  if (!payload)
  {
    Log::warn(LogCategory::server, "Refused a malformed terrain upload (" + std::to_string(message.bytes().size())
      + " bytes).");
    return;
  }

  const std::string name = uuids::to_string(payload->terrain);

  if (terrain::isChunkRequest(*payload))
  {
    handleTerrainChunkRequest(*payload, senderId);
    return;
  }

  const auto result = terrain::applyTerrainUpload(*m_terrainStore, *payload);

  if (result.unknownTerrain || result.notExpected)
  {
    if (m_terrainUploadWarned.insert(payload->terrain).second)
    {
      Log::warn(LogCategory::server, "Ignored a terrain upload for " + std::string(result.unknownTerrain
        ? "unknown terrain " + name : "terrain " + name + ": no upload is expected"));
    }

    return;
  }

  if (result.ignoredHashOnly > 0)
  {
    Log::warn(LogCategory::server, "Terrain " + name + ": ignored " + std::to_string(result.ignoredHashOnly)
      + " hash-only upload entries");
  }

  m_terrainStreamer.requeue(payload->terrain, result.applied);

  if (result.completed)
  {
    m_terrainUploadOwners.release(payload->terrain);
    const auto volume = m_terrainStore->find(payload->terrain);
    Log::info(LogCategory::server, "Terrain " + name + " uploaded: " + std::to_string(volume->chunks().size())
      + " chunk(s)");
  }
}

void ServerApp::handleTerrainEdit(const net::Message& message, const int32_t senderId)
{
  const std::string connection = std::to_string(senderId);

  const auto edit = terrain::unpackTerrainEdit(message);
  if (!edit)
  {
    Log::warn(LogCategory::server, "Refused a malformed terrain edit (" + std::to_string(message.bytes().size())
      + " bytes) from connection " + connection);
    return;
  }

  auto answer = terrain::paletteRemapOf(*edit);
  const auto result = terrain::applyTerrainEdit(*m_terrainStore, *edit);
  if (answer)
  {
    answer->accepted = result.refusal == terrain::TerrainEditRefusal::none;
  }

  if (result.refusal != terrain::TerrainEditRefusal::none)
  {
    const bool stalePaletteBrush = edit->kind == terrain::TerrainEditKind::brush
      && result.refusal == terrain::TerrainEditRefusal::paletteChanged;
    const std::pair<int32_t, uint64_t> stroke{ senderId, edit->strokeId };

    if (!stalePaletteBrush || m_lastPaletteRefusalStroke != stroke)
    {
      Log::warn(LogCategory::server, "Refused a terrain edit for terrain " + uuids::to_string(edit->terrain)
        + " from connection " + connection + ": " + std::string(terrain::refusalText(result.refusal)));
    }

    if (stalePaletteBrush)
    {
      m_lastPaletteRefusalStroke = stroke;
    }

    if (terrainEditRefusalNeedsResync(edit->kind, result.refusal))
    {
      resyncTerrainView(*edit, senderId);
    }
    else if (stalePaletteBrush)
    {
      // Each brush of the stroke can touch new chunks, and a full answer under their old revision would be dropped as
      // stale by the editor that predicted the brush. The stroke's release request fetches them.
      static_cast<void>(terrain::restampRefusedBrush(*m_terrainStore, *edit));
    }

    sendPaletteAnswer(senderId, answer);
    return;
  }

  if (!result.changed.empty())
  {
    m_terrainEcho.recordEdit(edit->terrain, result.changed, senderId);
  }

  // The chunks go out before the snapshot that carries the palette, so another view draws the old palette over the
  // new indices only for as long as the two messages take to arrive.
  if (result.paletteReplaced)
  {
    flushTerrainEcho(std::chrono::steady_clock::now(), true);
    broadcastSnapshot(net::SnapshotReason::assetChange);
  }

  sendPaletteAnswer(senderId, answer);
}

void ServerApp::resyncTerrainView(const terrain::TerrainEditPayload& edit, const int32_t senderId)
{
  const auto coords = terrain::restampRefusedRemap(*m_terrainStore, edit);
  if (!coords.empty())
  {
    m_terrainEcho.requestFull(edit.terrain, coords, senderId);
  }

  flushTerrainEcho(std::chrono::steady_clock::now(), true);
  broadcastSnapshot(net::SnapshotReason::editRefusedResync);
}

void ServerApp::finishProjectLoad()
{
  // New project/scene: any contact history belongs to the project we just swapped out.
  m_collisionSystem->reset();
  m_particleLifetimeSystem->reset();

  // unpack() leaves the scene stopped, and a loaded project stays that way until the editor presses play.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    Log::info(LogCategory::server, "Loaded project from editor: scene '" + scene->getName() + "' ("
      + std::to_string(scene->getObjectManager()->getAllObjects().size()) + " objects, stopped).");
  }

  broadcastSnapshot(net::SnapshotReason::projectLoad);
}

void ServerApp::startScriptsLogged(SceneAsset& scene) const
{
  try
  {
    startSceneScripts(scene);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, e.what());
  }
}

void ServerApp::stopScriptsLogged(SceneAsset& scene) const
{
  try
  {
    m_scriptSystem->stop(scene);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, e.what());
  }

  discardScriptBuffers();
}

void ServerApp::loadScene(const std::string& sceneUUID)
{
  const auto parsed = uuids::uuid::from_string(sceneUUID);
  if (!parsed.has_value())
  {
    return;
  }

  const auto scene = m_sceneManager->getScene(parsed.value());
  if (!scene)
  {
    // The sender switched to it locally; if it was removed before the sender heard, only a snapshot undoes that.
    broadcastSnapshot(net::SnapshotReason::editRefusedResync);
    return;
  }

  // Stop the outgoing scene's scripts before switching the active scene.
  if (const auto current = m_sceneManager->getCurrentScene())
  {
    stopScriptsLogged(*current);
  }

  const bool wasStopped = m_sceneManager->getSceneStatus() == SceneStatus::stopped;

  m_sceneManager->loadScene(scene);

  if (restoreTerrainOnSceneSwitch(wasStopped))
  {
    restoreTerrainAfterStop();
  }

  // New scene: contact history from the previous scene is meaningless here.
  m_collisionSystem->reset();
  m_particleLifetimeSystem->reset();

  Log::info(LogCategory::server, "Switched to scene '" + scene->getName() + "' ("
    + std::to_string(scene->getObjectManager()->getAllObjects().size()) + " objects, stopped).");

  broadcastSnapshot(net::SnapshotReason::sceneControl);
}
