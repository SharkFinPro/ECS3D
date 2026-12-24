#ifndef EDITBROADCAST_H
#define EDITBROADCAST_H

#include "Replication.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <uuid.h>
#include <vector>

class AssetRegistry;
class ObjectManager;
class SceneAsset;
enum class LogCategory;

namespace net {
  class Message;
}

// Object, component and scene script edits the server accepts are broadcast back as sceneEdit messages, which every
// view replays with applySceneEdit. A replayed op must leave a view holding what the server holds. An edit that
// creates whole subtrees is broadcast as its result instead: a restoreObject of what it made.
namespace replication {

enum class Broadcast {
  snapshot,
  replay,
  createdObjects
};

struct PlannedEdit {
  // What the server applies: the request, with any uuid it leaves to the server filled in.
  nlohmann::json edit;
  Broadcast broadcast = Broadcast::snapshot;
};

inline constexpr std::size_t maxCreatedObjectBytes = 32 * 1024 * 1024;

[[nodiscard]] PlannedEdit planSceneEdit(const nlohmann::json& edit);

// The messages for an applied createdObjects edit: the restoreObject of each new subtree, then, while the scene
// runs, the live values serialize() leaves out. nullopt when the result cannot go out as JSON or is over maxBytes:
// a snapshot packs the same objects much smaller, and the transport refuses a message over 64 MiB.
[[nodiscard]] std::optional<std::vector<net::Message>> buildCreatedObjectMessages(
  const ObjectManager& objectManager, const nlohmann::json& edit, std::size_t maxBytes = maxCreatedObjectBytes);

// The edit the server applies and then broadcasts, or nullopt when any op in it needs a snapshot instead. An
// addObject with no uuid is given one here, so every view creates the object under the server's uuid.
[[nodiscard]] std::optional<nlohmann::json> replayableEdit(const nlohmann::json& edit);

[[nodiscard]] net::Message buildSceneEditMessage(const nlohmann::json& edit);

struct AddedScript {
  uuids::uuid object;
  std::string className;
};

// The scripts an edit added, batched ops and restored subtrees included.
[[nodiscard]] std::vector<AddedScript> addedScripts(const nlohmann::json& edit);

// One editComponent per script the edit added that is still on its object. A script's field values come from
// the server's live instance, which a replayed addComponent cannot produce.
[[nodiscard]] std::vector<net::Message> buildAddedScriptEdits(const ObjectManager& objectManager,
                                                              const nlohmann::json& edit);

// What the server broadcasts for a scene script edit it applied, built after it synced the scripts. An added or
// edited script's field values follow as a setSceneScriptFields holding what the live instance took.
[[nodiscard]] std::vector<net::Message> buildSceneScriptEdits(const SceneAsset& scene, const nlohmann::json& edit);

// A view's side of a broadcast sceneEdit. A failure means the view no longer matches the server, so it is
// logged as an error.
SceneEditResult applyReplayedEdit(ObjectManager& objectManager, const net::Message& message,
                                  const AssetRegistry* assetRegistry, LogCategory category);

// The same for a view's scene, which also takes the scene script ops.
SceneEditResult applyReplayedEdit(SceneAsset& scene, const net::Message& message,
                                  const AssetRegistry* assetRegistry, LogCategory category);

}

#endif //EDITBROADCAST_H
