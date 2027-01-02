#include "ServerApp.h"
#include "ServerPolicy.h"
#include <AssetBroadcast.h>
#include <EditBroadcast.h>
#include <Replication.h>
#include <assets/AssetRegistry.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneScriptEdits.h>
#include <objects/ObjectManager.h>
#include <terrain/TerrainAddition.h>
#include <terrain/TerrainPaletteAnswer.h>
#include <terrain/TerrainStore.h>
#include <objects/components/Component.h>
#include <objects/components/Script.h>
#include <ScriptSystem.h>
#include <SceneObjectDiff.h>
#include <NetServer.h>
#include <Log.h>
#include <RefusalLog.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <chrono>
#include <exception>
#include <optional>
#include <string>
#include <vector>

namespace {
  struct TrackedEdit {
    replication::SceneEditResult result = replication::SceneEditResult::failed;
    bool tracked = false;
    sceneObjectDiff::Diff changes;
  };

  // Applies the edit; when `track` is set and it applied, also reports which objects it added and removed.
  TrackedEdit applyTracked(SceneAsset& scene, const nlohmann::json& json, const AssetRegistry* assets, const bool track)
  {
    auto& objects = *scene.getObjectManager();
    const auto before = track ? sceneObjectDiff::collectUUIDs(objects) : std::vector<uuids::uuid>{};

    TrackedEdit edit;
    edit.result = replication::isSceneScriptEdit(json)
      ? replication::applySceneScriptEdit(scene, json)
      : replication::applySceneEdit(objects, json, assets);

    if (track && edit.result == replication::SceneEditResult::applied)
    {
      edit.tracked = true;
      edit.changes = sceneObjectDiff::diff(before, sceneObjectDiff::collectUUIDs(objects));
    }

    return edit;
  }

  std::string describeRefusal(const replication::SceneEditResult result, const nlohmann::json& json)
  {
    // Read defensively. A payload of [] or {"op": 5} is valid JSON, so it reaches here - and value()
    // throws on a json that is not an object, or on a key that will not convert. Throwing out of the
    // log line would put this back in the run loop's generic catch, which is the outcome this handler
    // exists to replace.
    const auto op = json.is_object() && json.contains("op") && json.at("op").is_string()
      ? json.at("op").get<std::string>()
      : std::string("no op");

    return "Discarded a scene edit (" + op + "): " + std::string(describe(result)) + ".";
  }
}

void ServerApp::handleEditComponent(const net::Message& message, const int32_t senderId)
{
  // An editor changed a component: apply it to the authoritative scene, then broadcast it so every
  // other view (and the editing client, idempotently) converges.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    // Only an edit the authority actually applied gets rebroadcast. Rebroadcasting one it could not
    // apply would push every client away from the authoritative state, and a payload it could not parse
    // would fail identically on every one of them. Nothing below this point can rely on the message
    // being well formed either, since it re-reads it.
    std::optional<net::Message> broadcast;
    const auto result = replication::applyEditorComponentEdit(*scene->getObjectManager(), message, broadcast);

    if (result != replication::ComponentEditResult::applied)
    {
      reportBadMessage(senderId, "Discarded a component edit of " + std::to_string(message.size()) + " bytes: "
        + std::string(replication::describe(result)) + ".", componentEditRefusalSeverity(result));
      m_editVerdict.refuse(replication::describe(result));

      if (componentEditRefusalNeedsResync(result))
      {
        resyncRefusedEdit(net::SnapshotReason::editRefusedResync);
      }

      return;
    }

    m_editVerdict.noteApplied();
    m_netServer->broadcast(*broadcast);
    noteProjectEdit();

    // If the edit targets a Script, push the new field values into the live C# instance so the
    // running behavior reflects the change immediately (applying it only updates the data
    // layer; the C# instance is owned by ScriptSystem and needs an explicit write). The packed layout
    // mirrors Script::pack: [object uuid][type][className][fields].
    net::MessageReader reader(message);
    const auto objectUUID = uuids::uuid::from_string(reader.readString());

    if (objectUUID.has_value() && reader.read<ComponentType>() == ComponentType::script)
    {
      const auto className = reader.readString();
      const auto fields = nlohmann::json::parse(reader.readString(), nullptr, false);

      if (!fields.is_discarded())
      {
        RefusalLog refusals;
        m_scriptSystem->applyScriptFieldEdit(objectUUID.value(), className, fields, &refusals);
        reportRefusals(senderId, refusals);
      }
    }
  }
  else
  {
    m_editVerdict.refuse("no scene is loaded");
  }
}

void ServerApp::handleSceneEdit(const net::Message& message, const int32_t senderId)
{
  // An editor changed the scene graph: apply it, then broadcast it or what it created, or re-snapshot for an
  // op that can be sent neither way. The registry is passed so the prefab op can resolve its asset uuid.
  const auto scene = m_sceneManager->getCurrentScene();
  if (!scene)
  {
    reportBadMessage(senderId, "Discarded a scene edit: no scene is loaded.", BadMessageSeverity::refusal);
    m_editVerdict.refuse("no scene is loaded");
    return;
  }

  const auto parsed = replication::parseSceneEditMessage(message);
  if (!parsed)
  {
    reportBadMessage(senderId, "Discarded a scene edit of " + std::to_string(message.size())
      + " bytes: it is not JSON.", BadMessageSeverity::offense);
    m_editVerdict.refuse("it is not JSON");
    return;
  }

  const auto plan = replication::planSceneEdit(*parsed);
  const auto& json = plan.edit;

  const bool sceneScriptEdit = replication::isSceneScriptEdit(json);

  // Only an object edit can add or remove objects, and only a running scene has scripts to tell.
  const auto applied = applyTracked(*scene, json, m_assetRegistry.get(), !sceneScriptEdit && scriptsLive());

  if (applied.result != replication::SceneEditResult::applied)
  {
    reportBadMessage(senderId, describeRefusal(applied.result, json), sceneEditRefusalSeverity(applied.result));
    m_editVerdict.refuse(describe(applied.result));

    if (sceneEditRefusalNeedsResync(applied.result))
    {
      resyncRefusedEdit(net::SnapshotReason::editRefusedResync);
    }

    return;
  }

  m_editVerdict.noteApplied();

  // Pushed before the broadcast: its field sync reads the live instance back into the scene's blob, which
  // would otherwise overwrite the edit with the values the instance still holds.
  if (sceneScriptEdit)
  {
    RefusalLog refusals;
    pushSceneScriptFields(*scene, json, refusals);
    reportRefusals(senderId, refusals);
  }

  broadcastAppliedEdit(*scene, plan);
  noteProjectEdit();

  if (applied.tracked)
  {
    notifyObjectEvents(applied.changes.added, applied.changes.removed);
    broadcastStructuralChanges();
  }
}

void ServerApp::broadcastAppliedEdit(SceneAsset& scene, const replication::PlannedEdit& plan)
{
  if (plan.broadcast == replication::Broadcast::replay)
  {
    broadcastReplayedEdit(scene, plan.edit);
    return;
  }

  if (plan.broadcast == replication::Broadcast::createdObjects && broadcastCreatedObjects(scene, plan.edit))
  {
    return;
  }

  broadcastSnapshot(net::SnapshotReason::sceneEdit);
}

bool ServerApp::broadcastCreatedObjects(SceneAsset& scene, const nlohmann::json& edit) const
{
  // Synced first: the broadcast bodies carry the new scripts' field values.
  syncScripts(scene);

  const auto messages = replication::buildCreatedObjectMessages(*scene.getObjectManager(), edit);
  if (!messages)
  {
    return false;
  }

  for (const auto& message : *messages)
  {
    m_netServer->broadcast(message);
  }

  return true;
}

void ServerApp::broadcastReplayedEdit(SceneAsset& scene, const nlohmann::json& edit) const
{
  if (replication::isSceneScriptEdit(edit))
  {
    syncScripts(scene);

    for (const auto& message : replication::buildSceneScriptEdits(scene, edit))
    {
      m_netServer->broadcast(message);
    }

    return;
  }

  m_netServer->broadcast(replication::buildSceneEditMessage(edit));

  // Attaches an added script and stops a removed one, which a snapshot would otherwise have done.
  syncScripts(scene);

  for (const auto& message : replication::buildAddedScriptEdits(*scene.getObjectManager(), edit))
  {
    m_netServer->broadcast(message);
  }
}

void ServerApp::reportRefusals(const int32_t connId, const RefusalLog& refusals)
{
  if (!refusals.empty())
  {
    reportBadMessage(connId, refusals.combined(), BadMessageSeverity::refusal);
  }
}

void ServerApp::pushSceneScriptFields(const SceneAsset& scene, const nlohmann::json& edit,
                                      RefusalLog& refusals) const
{
  if (edit.value("op", std::string{}) != "setSceneScriptFields")
  {
    return;
  }

  const auto script = scene.findScript(edit.value("className", std::string{}));
  if (script)
  {
    m_scriptSystem->applySceneScriptFieldEdit(scene.getUUID(), script->getClassName(), script->getFields(),
                                              &refusals);
  }
}

void ServerApp::handleAddAsset(const net::Message& message, const int32_t senderId)
{
  // An editor imported/created an asset: register it in the authoritative registry and tell every view.
  nlohmann::json asset;
  try
  {
    asset = replication::unpackAddAsset(message);
  }
  catch (const std::exception&)
  {
    reportBadMessage(senderId, "Discarded a malformed addAsset.", BadMessageSeverity::offense);
    m_editVerdict.refuse("the asset could not be read");
    return;
  }

  const std::string type = asset.value("assetType", std::string{});
  std::optional<terrain::TerrainDescription> created;
  auto answer = terrain::paletteReplacementOf(asset, *m_assetRegistry, *m_terrainStore);
  RefusalLog refusals;
  const bool applied = replication::applyAddAssetWithTerrain(*m_assetRegistry, *m_sceneManager, m_componentRegistry,
                                                             *m_terrainStore, asset, true, &created, &refusals);
  if (answer)
  {
    answer->accepted = applied;
  }

  if (applied)
  {
    m_editVerdict.noteApplied();
    Log::info(LogCategory::server, "Registered asset (" + type + ").");
    // A scene can be added with some of its scripts skipped.
    reportRefusals(senderId, refusals);

    if (created)
    {
      onTerrainCreated(*created, senderId);
    }
  }
  else
  {
    reportBadMessage(senderId, addAssetRefusalReason(type, refusals), BadMessageSeverity::refusal);
    m_editVerdict.refuse("the asset could not be added");
  }

  noteProjectEdit();

  // A palette undo sends its setChunks just before this addAsset, so the chunks go out first, as they do for a remap.
  if (applied)
  {
    flushTerrainEcho(std::chrono::steady_clock::now(), true);
    broadcastAssetChange(replication::addAssetBroadcast(*m_assetRegistry, *m_sceneManager, asset));
  }
  else
  {
    resyncRefusedEdit(net::SnapshotReason::assetChange);
  }
  sendPaletteAnswer(senderId, answer);
}

void ServerApp::sendPaletteAnswer(const int32_t connId, const std::optional<terrain::PaletteAnswer>& answer) const
{
  // Sent behind the edit's snapshot, so the sender has applied it first - except when ResyncThrottle holds a refusal's
  // snapshot back, and the answer arrives before it.
  if (answer)
  {
    m_netServer->sendTo(connId, terrain::packPaletteAnswer(*answer));
  }
}

void ServerApp::broadcastAssetChange(const std::optional<net::Message>& change)
{
  // Reconciling the Script records with the compiled classes can change more than the edit did.
  if (change && !syncScriptAssets())
  {
    m_netServer->broadcast(*change);
    return;
  }

  broadcastSnapshot(net::SnapshotReason::assetChange);
}

void ServerApp::handleRenameAsset(const net::Message& message, const int32_t senderId)
{
  // An editor renamed an asset (a display-name override, or a scene's real name): apply it authoritatively and
  // tell every view.
  nlohmann::json op;
  try
  {
    op = replication::unpackRenameAsset(message);
  }
  catch (const std::exception&)
  {
    reportBadMessage(senderId, "Discarded a malformed renameAsset.", BadMessageSeverity::offense);
    m_editVerdict.refuse("the rename could not be read");
    return;
  }

  if (replication::applyRenameAsset(*m_assetRegistry, *m_sceneManager, op))
  {
    m_editVerdict.noteApplied();
    Log::info(LogCategory::server, "Renamed asset.");
    broadcastAssetChange(replication::renameAssetBroadcast(*m_assetRegistry, op));
  }
  else
  {
    // Re-snapshot so an editor that applied the rename locally converges on the server's state.
    reportBadMessage(senderId, "Refused asset rename.", BadMessageSeverity::refusal);
    resyncRefusedEdit(net::SnapshotReason::assetChange);
    m_editVerdict.refuse("the name is not available");
  }

  noteProjectEdit();
}

void ServerApp::handleSetModelSkeleton(const net::Message& message, const int32_t senderId)
{
  nlohmann::json op;
  try
  {
    op = replication::unpackSetModelSkeleton(message);
  }
  catch (const std::exception&)
  {
    reportBadMessage(senderId, "Discarded a malformed setModelSkeleton.", BadMessageSeverity::offense);
    m_editVerdict.refuse("the skeleton change could not be read");
    return;
  }

  if (replication::applySetModelSkeleton(*m_assetRegistry, op))
  {
    m_editVerdict.noteApplied();
    Log::info(LogCategory::server, "Set a model's skeleton.");
    broadcastAssetChange(replication::setModelSkeletonBroadcast(*m_assetRegistry, op));
  }
  else
  {
    reportBadMessage(senderId, "Refused a model's skeleton.", BadMessageSeverity::refusal);
    resyncRefusedEdit(net::SnapshotReason::assetChange);
    m_editVerdict.refuse("the model or skeleton is not available");
  }

  noteProjectEdit();
}

void ServerApp::handleRemoveAsset(const net::Message& message, const int32_t senderId)
{
  // An editor deleted an asset: drop the record (a scene leaves the SceneManager too) and tell every view.
  // References dangle by design (lookups null-tolerate a missing uuid).
  nlohmann::json op;
  try
  {
    op = replication::unpackRemoveAsset(message);
  }
  catch (const std::exception&)
  {
    reportBadMessage(senderId, "Discarded a malformed removeAsset.", BadMessageSeverity::offense);
    m_editVerdict.refuse("the removal could not be read");
    return;
  }

  // Built first, since it describes the record the removal drops.
  const auto change = replication::removeAssetBroadcast(*m_assetRegistry, op);
  if (!replication::applyRemoveAsset(*m_assetRegistry, *m_sceneManager, op))
  {
    reportBadMessage(senderId, "Refused to remove an asset: it is unknown, or it is the active or only scene.",
                     BadMessageSeverity::refusal);
    resyncRefusedEdit(net::SnapshotReason::assetChange);
    m_editVerdict.refuse("the asset is unknown, or it is the active or only scene");
  }
  else
  {
    m_editVerdict.noteApplied();
    Log::info(LogCategory::server, "Removed asset.");
    broadcastAssetChange(change);
  }

  noteProjectEdit();
}
