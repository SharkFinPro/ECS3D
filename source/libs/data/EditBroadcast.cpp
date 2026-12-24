#include "EditBroadcast.h"
#include "NewUuid.h"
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
#include <memory>
#include <string_view>

namespace replication {

namespace {
  // Each of these gives the same result on a view as on the server. A Terrain component is included: it only
  // names a volume by uuid, and every view's TerrainBinder binds it on the next frame.
  constexpr std::array<std::string_view, 9> replayableOps = {
    "renameObject", "addComponent", "removeComponent", "addObject", "removeObject", "removeSubtree",
    "reparentObject", "reorderObject", "restoreObject"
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

  nlohmann::json withObjectUUID(const nlohmann::json& edit)
  {
    auto filled = edit;
    if (!filled.contains("uuid"))
    {
      filled["uuid"] = uuids::to_string(newUuid());
    }

    return filled;
  }

  std::optional<nlohmann::json> replayableOp(const nlohmann::json& edit)
  {
    const auto op = opName(edit);
    if (std::ranges::find(replayableOps, op) == replayableOps.end())
    {
      return std::nullopt;
    }

    return op == "addObject" ? withObjectUUID(edit) : edit;
  }

  std::optional<nlohmann::json> creatingOp(const nlohmann::json& edit)
  {
    const auto op = opName(edit);
    if (op != "duplicateObject" && op != "instantiatePrefab")
    {
      return std::nullopt;
    }

    return withObjectUUID(edit);
  }

  using OpFilter = std::optional<nlohmann::json> (*)(const nlohmann::json&);

  // The edit passed through filter, or nullopt unless it takes the op, or every op of a batch.
  std::optional<nlohmann::json> filterEdit(const nlohmann::json& edit, const OpFilter filter)
  {
    if (opName(edit) != "batch")
    {
      return filter(edit);
    }

    const auto ops = edit.find("ops");
    if (ops == edit.end() || !ops->is_array() || ops->empty())
    {
      return std::nullopt;
    }

    auto filtered = edit;
    for (auto& subEdit : filtered.at("ops"))
    {
      auto op = filter(subEdit);
      if (!op)
      {
        return std::nullopt;
      }

      subEdit = std::move(*op);
    }

    return filtered;
  }

  std::vector<nlohmann::json> opsOf(const nlohmann::json& edit)
  {
    return opName(edit) == "batch" ? edit.at("ops").get<std::vector<nlohmann::json>>()
                                   : std::vector<nlohmann::json>{ edit };
  }

  void collectRestoredScripts(const nlohmann::json& body, std::vector<AddedScript>& added)
  {
    const auto object = uuids::uuid::from_string(body.value("uuid", std::string{}));
    if (object.has_value() && body.contains("scripts"))
    {
      for (const auto& script : body.at("scripts"))
      {
        // Loading tolerates an entry that is not an object.
        if (script.is_object())
        {
          added.push_back({ object.value(), script.value("className", std::string{}) });
        }
      }
    }

    if (body.contains("children"))
    {
      for (const auto& child : body.at("children"))
      {
        collectRestoredScripts(child, added);
      }
    }
  }

  // Only called for an edit applySceneEdit accepted, so the fields it read are present and well formed.
  void collectAddedScript(const nlohmann::json& edit, std::vector<AddedScript>& added)
  {
    if (opName(edit) == "restoreObject")
    {
      collectRestoredScripts(edit.at("body"), added);
      return;
    }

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

  std::size_t siblingIndex(const ObjectManager& objectManager, const std::shared_ptr<Object>& object)
  {
    const auto parent = object->getParent();
    const auto& siblings = parent ? parent->getChildren() : objectManager.getObjects();

    return static_cast<std::size_t>(std::ranges::find(siblings, object) - siblings.begin());
  }

  // The objects the ops created, leaving out one inside another's subtree: the outer body already holds it.
  std::vector<std::shared_ptr<Object>> createdRoots(const ObjectManager& objectManager, const nlohmann::json& edit)
  {
    std::vector<std::shared_ptr<Object>> created;
    for (const auto& op : opsOf(edit))
    {
      const auto uuid = uuids::uuid::from_string(op.value("uuid", std::string{}));
      if (const auto object = uuid ? objectManager.getObjectByUUID(*uuid) : nullptr)
      {
        created.push_back(object);
      }
    }

    const auto all = created;
    std::erase_if(created, [&all](const auto& object) {
      return std::ranges::any_of(all, [&object](const auto& other) { return other->isAncestorOf(object); });
    });

    return created;
  }

  // Each creating op appends to its parent, so restoring in op order gives siblings ascending indices, each right
  // for the list it is inserted into.
  nlohmann::json restoreEdit(const ObjectManager& objectManager, const std::vector<std::shared_ptr<Object>>& roots)
  {
    std::vector<nlohmann::json> ops;
    for (const auto& root : roots)
    {
      const auto parent = root->getParent();
      const auto parentUUID = parent ? parent->getUUID() : uuids::uuid{};
      ops.push_back(buildRestoreObject(root->serialize(), parent ? &parentUUID : nullptr,
                                       siblingIndex(objectManager, root)));
    }

    return ops.size() == 1 ? ops.front() : buildBatch(ops);
  }
}

PlannedEdit planSceneEdit(const nlohmann::json& edit)
{
  if (auto replay = replayableEdit(edit))
  {
    return { std::move(*replay), Broadcast::replay };
  }

  if (auto creating = filterEdit(edit, creatingOp))
  {
    return { std::move(*creating), Broadcast::createdObjects };
  }

  return { edit, Broadcast::snapshot };
}

std::optional<std::vector<net::Message>> buildCreatedObjectMessages(const ObjectManager& objectManager,
                                                                    const nlohmann::json& edit,
                                                                    const std::size_t maxBytes)
{
  const auto roots = createdRoots(objectManager, edit);
  if (roots.empty())
  {
    return std::nullopt;
  }

  std::vector<net::Message> messages;
  try
  {
    messages.push_back(buildSceneEditMessage(restoreEdit(objectManager, roots)));
  }
  catch (const nlohmann::json::exception&)
  {
    // A name a script set need not be valid UTF-8, which dump() refuses.
    return std::nullopt;
  }

  if (messages.front().size() > maxBytes)
  {
    return std::nullopt;
  }

  if (objectManager.isStarted())
  {
    for (const auto& root : roots)
    {
      messages.push_back(buildObjectComponentsChanged(*root));
    }
  }

  return messages;
}

std::optional<nlohmann::json> replayableEdit(const nlohmann::json& edit)
{
  // Never inside a batch, which applySceneEdit applies and so refuses with one of these in it.
  if (isSceneScriptEdit(edit))
  {
    return edit;
  }

  return filterEdit(edit, replayableOp);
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
