#include "ConvexHullFromModel.h"
#include "ConvexHullRebuild.h"
#include "ModelShapeFromCache.h"
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <Log.h>

bool rebuildHullFromModel(ConvexMeshCollider& collider, GpuAssetCache* assetCache, const uuids::uuid& modelUUID,
                          const bool reportUnchanged)
{
  if (!assetCache || modelUUID.is_nil())
  {
    Log::warn(LogCategory::editor, "Convex hull: there is no source model to build from");
    return false;
  }

  const auto shape = readModelShape(*assetCache, modelUUID);
  if (!shape)
  {
    Log::warn(LogCategory::editor, "Convex hull: the source model is unknown or could not be loaded");
    return false;
  }

  return rebuildHullFromPoints(collider, shape->positions, modelUUID, reportUnchanged);
}
