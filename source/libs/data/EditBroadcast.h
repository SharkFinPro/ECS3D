#ifndef EDITBROADCAST_H
#define EDITBROADCAST_H

#include "Replication.h"
#include <nlohmann/json.hpp>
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

// Object, component and scene script edits the server accepts are broadcast back as sceneEdit messages, which every view
// replays with applySceneEdit. A replayed op must leave a view holding what the server holds.
namespace replication {

// The edit the server applies and then broadcasts, or nullopt when any op in it needs a snapshot instead. An
// addObject with no uuid is given one here, so every view creates the object under the server's uuid.
[[nodiscard]] std::optional<nlohmann::json> replayableEdit(const nlohmann::json& edit);

[[nodiscard]] net::Message buildSceneEditMessage(const nlohmann::json& edit);

struct AddedScript {
  uuids::uuid object;
  std::string className;
};

// The scripts an edit added, batched ops included.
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
