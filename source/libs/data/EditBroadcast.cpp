#include "EditBroadcast.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/Script.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneScriptEdits.h"
#include "Log.h"
#include <Protocol.h>
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <random>
#include <string_view>

namespace replication {

namespace {
  // Each of these gives the same result on a view as on the server. A Terrain component is included: it only
  // names a volume by uuid, and every view's TerrainBinder binds it on the next frame.
  constexpr std::array<std::string_view, 8> replayableOps = {
    "renameObject", "addComponent", "removeComponent", "addObject", "removeObject", "removeSubtree",
    "reparentObject", "reorderObject"
  };

  std::string opName(const nlohmann::json& edit)
  {
    if (!edit.is_object())
    {
      return {};
    }

    const auto op = edit.find("op");

    return op != edit.end() && op->is_string() ? op->get<std::string>() : std::string{};
  }

  uuids::uuid newObjectUUID()
  {
    thread_local std::mt19937 rng = [] {
      std::random_device device;
      std::array<int, std::mt19937::state_size> seedData{};
      std::ranges::generate(seedData, std::ref(device));
      std::seed_seq sequence(seedData.begin(), seedData.end());

      return std::mt19937(sequence);
    }();

    return uuids::uuid_random_generator{ rng }();
  }

  std::optional<nlohmann::json> replayableOp(const nlohmann::json& edit)
  {
    const auto op = opName(edit);
    if (std::ranges::find(replayableOps, op) == replayableOps.end())
    {
      return std::nullopt;
    }

    auto replay = edit;
    if (op == "addObject" && !replay.contains("uuid"))
    {
      replay["uuid"] = uuids::to_string(newObjectUUID());
    }

    return replay;
  }

  // Only called for an edit applySceneEdit accepted, so the fields it read are present and well formed.
  void collectAddedScript(const nlohmann::json& edit, std::vector<AddedScript>& added)
  {
    if (opName(edit) != "addComponent" || edit.value("component", std::string{}) != "Script")
    {
      return;
    }

    const auto& source = edit.contains("data") ? edit.at("data") : edit;
    const auto className = source.value("className", std::string{});
    const auto object = uuids::uuid::from_string(edit.value("object", std::string{}));

    if (object.has_value() && !className.empty())
    {
      added.push_back({ object.value(), className });
    }
  }

  std::shared_ptr<Component> findScript(const Object& object, const std::string& className)
  {
    for (const auto& component : object.getScripts())
    {
      if (const auto script = std::dynamic_pointer_cast<Script>(component);
          script && script->getClassName() == className)
      {
        return component;
      }
    }

    return nullptr;
  }

  void logReplayFailure(const std::optional<nlohmann::json>& edit, const SceneEditResult result,
                        const LogCategory category)
  {
    if (result == SceneEditResult::applied)
    {
      return;
    }

    const auto op = edit ? opName(*edit) : std::string{};

    Log::error(category, "Could not replay a scene edit (" + (op.empty() ? std::string("no op") : op) + "): " +
                           std::string(describe(result)) + "; the view may be out of sync until the next snapshot.");
  }
}

std::optional<nlohmann::json> replayableEdit(const nlohmann::json& edit)
{
  // Never inside a batch, which applySceneEdit applies and so refuses with one of these in it.
  if (isSceneScriptEdit(edit))
  {
    return edit;
  }

  if (opName(edit) != "batch")
  {
    return replayableOp(edit);
  }

  const auto ops = edit.find("ops");
  if (ops == edit.end() || !ops->is_array() || ops->empty())
  {
    return std::nullopt;
  }

  auto replay = edit;
  for (auto& subEdit : replay.at("ops"))
  {
    auto replayed = replayableOp(subEdit);
    if (!replayed)
    {
      return std::nullopt;
    }

    subEdit = std::move(*replayed);
  }

  return replay;
}

net::Message buildSceneEditMessage(const nlohmann::json& edit)
{
  const auto payload = edit.dump();

  net::Message message(net::MessageType::sceneEdit);
  message.appendBytes({ reinterpret_cast<const uint8_t*>(payload.data()), payload.size() });

  return message;
}

std::vector<AddedScript> addedScripts(const nlohmann::json& edit)
{
  std::vector<AddedScript> added;

  if (opName(edit) != "batch")
  {
    collectAddedScript(edit, added);
    return added;
  }

  for (const auto& subEdit : edit.at("ops"))
  {
    collectAddedScript(subEdit, added);
  }

  return added;
}

std::vector<net::Message> buildAddedScriptEdits(const ObjectManager& objectManager, const nlohmann::json& edit)
{
  std::vector<net::Message> messages;

  for (const auto& [objectUUID, className] : addedScripts(edit))
  {
    const auto object = objectManager.getObjectByUUID(objectUUID);
    if (!object)
    {
      continue;
    }

    if (const auto script = findScript(*object, className))
    {
      messages.push_back(buildComponentEdit(objectUUID, script));
    }
  }

  return messages;
}

std::vector<net::Message> buildSceneScriptEdits(const SceneAsset& scene, const nlohmann::json& edit)
{
  const auto op = opName(edit);
  std::vector<net::Message> messages;

  // The sent values may not be what the instance took, so only the server's are passed on.
  if (op != "setSceneScriptFields")
  {
    messages.push_back(buildSceneEditMessage(edit));
  }

  if (op != "addSceneScript" && op != "setSceneScriptFields")
  {
    return messages;
  }

  if (const auto script = scene.findScript(edit.value("className", std::string{})))
  {
    messages.push_back(
      buildSceneEditMessage(buildSetSceneScriptFields(script->getClassName(), script->getFields())));
  }

  return messages;
}

SceneEditResult applyReplayedEdit(ObjectManager& objectManager, const net::Message& message,
                                  const AssetRegistry* assetRegistry, const LogCategory category)
{
  const auto edit = parseSceneEditMessage(message);
  const auto result = edit ? applySceneEdit(objectManager, *edit, assetRegistry) : SceneEditResult::malformedEdit;
  logReplayFailure(edit, result, category);

  return result;
}

SceneEditResult applyReplayedEdit(SceneAsset& scene, const net::Message& message,
                                  const AssetRegistry* assetRegistry, const LogCategory category)
{
  const auto edit = parseSceneEditMessage(message);
  if (!edit || !isSceneScriptEdit(*edit))
  {
    return applyReplayedEdit(*scene.getObjectManager(), message, assetRegistry, category);
  }

  const auto result = applySceneScriptEdit(scene, *edit);
  logReplayFailure(edit, result, category);

  return result;
}

}
