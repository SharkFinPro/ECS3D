#ifndef MODELSHAPEFROMCACHE_H
#define MODELSHAPEFROMCACHE_H

#include "StaticMeshRebuild.h"
#include <uuid.h>
#include <memory>
#include <optional>

class GpuAssetCache;

// The CPU geometry of a model asset. Both load the model in full where it is not loaded yet, and answer nullopt
// (already logged) for one that is unknown or cannot be loaded.
[[nodiscard]] std::optional<ModelShape> readModelShape(GpuAssetCache& assetCache, const uuids::uuid& modelUUID);

// readModelShape without the copy, cheap enough to ask every frame once the model is loaded.
[[nodiscard]] std::optional<ModelSize> readModelSize(GpuAssetCache& assetCache, const uuids::uuid& modelUUID);

// readModelShape over the cache; every model is unknown to a null one.
[[nodiscard]] ModelShapeReader modelShapeReader(std::shared_ptr<GpuAssetCache> assetCache);

#endif //MODELSHAPEFROMCACHE_H
