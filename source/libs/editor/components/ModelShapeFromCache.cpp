#include "ModelShapeFromCache.h"
#include <GpuAssetCache.h>
#include <Log.h>
#include <VulkanEngine/components/assets/objects/Model.h>
#include <exception>
#include <string>
#include <utility>

namespace {
  // Calls read(model), or answers nullopt after logging why the model gave nothing.
  template <typename Read>
  auto withModel(GpuAssetCache& assetCache, const uuids::uuid& modelUUID, const Read& read)
    -> std::optional<decltype(read(*assetCache.getModel(modelUUID)))>
  {
    try
    {
      const auto model = assetCache.getModel(modelUUID);
      if (!model)
      {
        return std::nullopt;
      }

      return read(*model);
    }
    catch (const std::exception& e)
    {
      Log::warn(LogCategory::editor, std::string("The source model could not be loaded: ") + e.what());
      return std::nullopt;
    }
  }
}

std::optional<ModelShape> readModelShape(GpuAssetCache& assetCache, const uuids::uuid& modelUUID)
{
  return withModel(assetCache, modelUUID, [](const vke::Model& model) {
    ModelShape shape;
    shape.positions.reserve(model.getVertices().size());

    for (const auto& vertex : model.getVertices())
    {
      shape.positions.push_back(vertex.pos);
    }

    shape.indices = model.getIndices();

    return shape;
  });
}

std::optional<ModelSize> readModelSize(GpuAssetCache& assetCache, const uuids::uuid& modelUUID)
{
  return withModel(assetCache, modelUUID, [](const vke::Model& model) {
    return ModelSize{ model.getVertices().size(), model.getIndices().size() / 3 };
  });
}

ModelShapeReader modelShapeReader(std::shared_ptr<GpuAssetCache> assetCache)
{
  return [cache = std::move(assetCache)](const uuids::uuid& modelUUID) -> std::optional<ModelShape> {
    return cache ? readModelShape(*cache, modelUUID) : std::nullopt;
  };
}
