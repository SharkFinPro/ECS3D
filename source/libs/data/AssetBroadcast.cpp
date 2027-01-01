#include "AssetBroadcast.h"
#include "Replication.h"
#include "assets/AssetRegistry.h"
#include "edits/AssetWireType.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"
#include "Log.h"
#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>
#include <vector>

namespace replication {

namespace {
  std::optional<uuids::uuid> uuidOf(const nlohmann::json& asset)
  {
    return uuids::uuid::from_string(asset.value("uuid", std::string{}));
  }

  bool isNameKeyed(const AssetType type)
  {
    return carriesBody(type) || type == AssetType::Scene;
  }

  // The record an applied addAsset left behind, which keeps an older uuid when the name or class already had one.
  const AssetRecord* addedRecord(const AssetRegistry& assetRegistry, const nlohmann::json& asset)
  {
    const auto type = edits::assetTypeFromWireString(asset.value("assetType", std::string{}));
    const auto uuid = uuidOf(asset);
    if (type == AssetType::Unknown || type == AssetType::Terrain || !uuid)
    {
      return nullptr;
    }

    // A scene's requested name may have been taken, so only its uuid finds it.
    const auto key = type == AssetType::Scene
                       ? std::string{}
                       : asset.value(isNameKeyed(type) ? "name" : "path", std::string{});
    const auto* record = key.empty() ? nullptr : assetRegistry.getByPath(key);
    if (!record)
    {
      record = assetRegistry.getByUUID(*uuid);
    }

    return record && record->type == type ? record : nullptr;
  }

  nlohmann::json describeRecord(const AssetRecord& record)
  {
    return {
      { "assetType", edits::assetTypeToWireString(record.type) },
      { "uuid", uuids::to_string(record.uuid) },
      { "path", record.path },
      { "name", isNameKeyed(record.type) ? record.path : std::string{} },
      { "className", record.className },
      { "body", record.body },
      { "displayName", record.displayName },
      { "skeleton", record.skeleton.is_nil() ? std::string{} : uuids::to_string(record.skeleton) }
    };
  }

  bool isReplayedRecord(const AssetRegistry& assetRegistry, const nlohmann::json& op)
  {
    const auto uuid = uuidOf(op);
    const auto* record = uuid ? assetRegistry.getByUUID(*uuid) : nullptr;

    return record && record->type != AssetType::Terrain;
  }

  bool sameRecord(const AssetRecord& a, const AssetRecord& b)
  {
    return a.type == b.type && a.path == b.path && a.className == b.className && a.body == b.body &&
           a.displayName == b.displayName && a.skeleton == b.skeleton;
  }

  // Drops the records the registry would let win over the server's: its key, and a script's class.
  void evictRivals(AssetRegistry& assetRegistry, const AssetRecord& record)
  {
    std::vector<uuids::uuid> rivals;
    for (const auto& [uuid, held] : assetRegistry.getAssets())
    {
      const bool sameKey = !record.path.empty() && held.path == record.path;
      const bool sameClass = record.type == AssetType::Script && held.type == AssetType::Script &&
                             !record.className.empty() && held.className == record.className;
      if (uuid != record.uuid && (sameKey || sameClass))
      {
        rivals.push_back(uuid);
      }
    }

    for (const auto& uuid : rivals)
    {
      assetRegistry.removeAsset(uuid);
    }
  }

  bool putRecord(AssetRegistry& assetRegistry, AssetRecord record)
  {
    if (const auto* held = assetRegistry.getByUUID(record.uuid))
    {
      if (sameRecord(*held, record))
      {
        return true;
      }

      // Not on the wire: the server re-snapshots when the compiled scripts change it.
      record.scriptKind = held->scriptKind;
      record.hasPreview = held->hasPreview;
      assetRegistry.removeAsset(record.uuid);
    }

    evictRivals(assetRegistry, record);
    assetRegistry.registerAsset(record);

    return assetRegistry.getByUUID(record.uuid) != nullptr;
  }

  bool nameScene(AssetRegistry& assetRegistry, SceneManager& sceneManager, const uuids::uuid& uuid,
                 const std::string& name)
  {
    const auto scene = sceneManager.getScene(uuid);
    if (!scene)
    {
      return false;
    }

    scene->setName(name);

    return putRecord(assetRegistry, { .uuid = uuid, .type = AssetType::Scene, .path = name });
  }

  bool addBroadcastAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager,
                         const std::shared_ptr<ComponentRegistry>& componentRegistry, const nlohmann::json& asset)
  {
    const auto uuid = uuidOf(asset);
    const auto type = edits::assetTypeFromWireString(asset.value("assetType", std::string{}));
    if (!uuid)
    {
      return false;
    }

    if (type == AssetType::Scene)
    {
      if (!sceneManager.getScene(*uuid) &&
          !applyAddAsset(assetRegistry, sceneManager, componentRegistry, asset))
      {
        return false;
      }

      // The add may have suffixed the name around a scene this view has not heard the server rename yet.
      return nameScene(assetRegistry, sceneManager, *uuid, asset.value("name", std::string{}));
    }

    return putRecord(assetRegistry, { .uuid = *uuid, .type = type, .path = asset.value("path", std::string{}),
                                      .className = asset.value("className", std::string{}),
                                      .body = asset.value("body", std::string{}),
                                      .displayName = asset.value("displayName", std::string{}),
                                      .skeleton = skeletonOf(asset) });
  }

  bool renameBroadcastAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager, const nlohmann::json& op)
  {
    const auto uuid = uuidOf(op);
    if (!uuid)
    {
      return false;
    }

    const auto name = op.value("displayName", std::string{});
    // A scene is found by the manager: its record can be out of the registry while another scene holds the name.
    if (sceneManager.getScene(*uuid))
    {
      return nameScene(assetRegistry, sceneManager, *uuid, name);
    }

    // Unknown when this view already removed it and the server has not said so yet.
    const auto* record = assetRegistry.getByUUID(*uuid);
    if (record && record->displayName != name)
    {
      assetRegistry.renameAsset(*uuid, name);
    }

    return true;
  }

  // An unknown model is one this view already removed, as for a rename.
  bool setBroadcastSkeleton(AssetRegistry& assetRegistry, const nlohmann::json& op)
  {
    const auto uuid = uuidOf(op);
    if (!uuid)
    {
      return false;
    }

    assetRegistry.setModelSkeleton(*uuid, skeletonOf(op));

    return true;
  }

  bool removeBroadcastAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager, const nlohmann::json& op)
  {
    const auto uuid = uuidOf(op);
    if (!uuid || (sceneManager.getScene(*uuid) && !sceneManager.removeScene(*uuid)))
    {
      return false;
    }

    assetRegistry.removeAsset(*uuid);

    return true;
  }

  bool applyByType(AssetRegistry& assetRegistry, SceneManager& sceneManager,
                   const std::shared_ptr<ComponentRegistry>& componentRegistry, const net::Message& message)
  {
    switch (message.getType())
    {
      case net::MessageType::addAsset:
        return addBroadcastAsset(assetRegistry, sceneManager, componentRegistry, unpackAddAsset(message));
      case net::MessageType::renameAsset:
        return renameBroadcastAsset(assetRegistry, sceneManager, unpackRenameAsset(message));
      case net::MessageType::removeAsset:
        return removeBroadcastAsset(assetRegistry, sceneManager, unpackRemoveAsset(message));
      case net::MessageType::setModelSkeleton:
        return setBroadcastSkeleton(assetRegistry, unpackSetModelSkeleton(message));
      default:
        return false;
    }
  }
}

std::optional<net::Message> addAssetBroadcast(const AssetRegistry& assetRegistry, const SceneManager& sceneManager,
                                              const nlohmann::json& asset)
{
  const auto* record = addedRecord(assetRegistry, asset);
  if (!record)
  {
    return std::nullopt;
  }

  auto described = describeRecord(*record);
  if (record->type == AssetType::Scene)
  {
    const auto scene = sceneManager.getScene(record->uuid);
    if (!scene)
    {
      return std::nullopt;
    }

    try
    {
      described["body"] = scene->serialize().dump();
    }
    catch (const nlohmann::json::exception&)
    {
      // A name a script set need not be valid UTF-8, which dump() refuses.
      return std::nullopt;
    }
  }

  return packAddAsset(described);
}

std::optional<net::Message> renameAssetBroadcast(const AssetRegistry& assetRegistry, const nlohmann::json& op)
{
  return isReplayedRecord(assetRegistry, op) ? std::optional(packRenameAsset(op)) : std::nullopt;
}

std::optional<net::Message> setModelSkeletonBroadcast(const AssetRegistry& assetRegistry, const nlohmann::json& op)
{
  return isReplayedRecord(assetRegistry, op) ? std::optional(packSetModelSkeleton(op)) : std::nullopt;
}

std::optional<net::Message> removeAssetBroadcast(const AssetRegistry& assetRegistry, const nlohmann::json& op)
{
  return isReplayedRecord(assetRegistry, op) ? std::optional(packRemoveAsset(op)) : std::nullopt;
}

bool applyAssetBroadcast(AssetRegistry& assetRegistry, SceneManager& sceneManager,
                         const std::shared_ptr<ComponentRegistry>& componentRegistry, const net::Message& message,
                         const LogCategory category)
{
  std::string reason = "the registry would not take it";
  try
  {
    if (applyByType(assetRegistry, sceneManager, componentRegistry, message))
    {
      return true;
    }
  }
  catch (const std::exception& e)
  {
    reason = e.what();
  }

  Log::error(category, "Could not apply an asset change from the server: " + reason +
                         "; the view may be out of sync until the next snapshot.");

  return false;
}

}
