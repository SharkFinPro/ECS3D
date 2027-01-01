#ifndef ASSETREFERENCES_H
#define ASSETREFERENCES_H

#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <uuid.h>

class AssetRegistry;
class Object;
class SceneManager;
namespace terrain { class TerrainStore; }

// Whether any of the object's components or scripts mention the asset uuid in their serialized form. Searching
// the serialized form keeps this generic (no component type named here); any field holding the uuid text matches,
// whatever its type.
[[nodiscard]] bool objectReferencesAsset(const std::shared_ptr<Object>& object, const std::string& uuidString);

// Count the object nodes within a serialized prefab body (one Object tree) that reference the uuid.
[[nodiscard]] int countReferencesInPrefabNode(const nlohmann::json& node, const std::string& uuidString);

// How many objects reference an asset by uuid, for the delete-confirmation modal's warning. Scans the
// replicated scenes' objects and scene scripts, and every prefab body - the two places an object tree lives editor-side.
// With a terrain store, a scene object whose terrain palette names the asset as ground physics counts too.
[[nodiscard]] int countAssetReferences(const SceneManager& sceneManager, const AssetRegistry& assetRegistry,
                                       const uuids::uuid& assetUUID,
                                       const terrain::TerrainStore* terrainStore = nullptr);

#endif //ASSETREFERENCES_H
