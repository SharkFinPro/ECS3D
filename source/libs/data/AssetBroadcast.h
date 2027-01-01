#ifndef ASSETBROADCAST_H
#define ASSETBROADCAST_H

#include <nlohmann/json_fwd.hpp>
#include <memory>
#include <optional>

class AssetRegistry;
class ComponentRegistry;
class SceneManager;
enum class LogCategory;

namespace net {
  class Message;
}

// Asset edits the server accepts are broadcast back as addAsset, renameAsset, setModelSkeleton and removeAsset
// messages describing what its registry ended up with. A terrain asset is left to the snapshot, which also carries
// its volume.
namespace replication {

// Built after the server applied the add. nullopt keeps the snapshot.
[[nodiscard]] std::optional<net::Message> addAssetBroadcast(const AssetRegistry& assetRegistry,
                                                            const SceneManager& sceneManager,
                                                            const nlohmann::json& asset);

// Built after the server applied the rename.
[[nodiscard]] std::optional<net::Message> renameAssetBroadcast(const AssetRegistry& assetRegistry,
                                                               const nlohmann::json& op);

// Built after the server applied the change.
[[nodiscard]] std::optional<net::Message> setModelSkeletonBroadcast(const AssetRegistry& assetRegistry,
                                                                    const nlohmann::json& op);

// Built before the server applies the removal, while the record still says what it is.
[[nodiscard]] std::optional<net::Message> removeAssetBroadcast(const AssetRegistry& assetRegistry,
                                                               const nlohmann::json& op);

// A view's side of the four messages. The server's record replaces whatever the view holds under its uuid or
// name, and a change the view already made is left alone. A failure is logged as an error.
bool applyAssetBroadcast(AssetRegistry& assetRegistry, SceneManager& sceneManager,
                         const std::shared_ptr<ComponentRegistry>& componentRegistry, const net::Message& message,
                         LogCategory category);

}

#endif //ASSETBROADCAST_H
