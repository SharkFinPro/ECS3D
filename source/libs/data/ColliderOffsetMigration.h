#ifndef COLLIDEROFFSETMIGRATION_H
#define COLLIDEROFFSETMIGRATION_H

#include <memory>
#include <vector>

class AssetRegistry;
class ComponentRegistry;
class SceneAsset;

// For a project saved without a format version, whose collider offsets were added in world space. Rewrites the
// offsets in the scenes and prefab bodies so every collider keeps its world center at the authored pose. The
// scenes must not be running.
void migrateColliderOffsets(const std::vector<std::shared_ptr<SceneAsset>>& scenes, AssetRegistry& assets,
                            const std::shared_ptr<ComponentRegistry>& componentRegistry);

#endif //COLLIDEROFFSETMIGRATION_H
